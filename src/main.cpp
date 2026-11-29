#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>

#include "system_prompt.hpp"

using namespace geode::prelude;

namespace TBRExecutor {
    constexpr int MAX_OPERATIONS = 100;

    // Alocado no heap e nunca destruído: evita liberar objetos do cocos
    // durante o encerramento do jogo.
    static auto& objects() {
        static auto* map = new std::map<std::string, Ref<GameObject>>();
        return *map;
    }
    static unsigned int s_nextID = 1;

    static void reset() {
        objects().clear();
        s_nextID = 1;
    }

    static bool isAlive(LevelEditorLayer* editor, GameObject* target) {
        if (!editor || !editor->m_objects || !target)
            return false;
        return editor->m_objects->containsObject(target);
    }

    static float number(matjson::Value const& value, char const* key, float fallback) {
        if (!value.isObject() || !value.contains(key))
            return fallback;
        auto result = value[key].asDouble();
        if (!result)
            return fallback;
        double n = result.unwrap();
        if (!std::isfinite(n) || n < -100000.0 || n > 100000.0)
            return fallback;
        return static_cast<float>(n);
    }

    static std::string stringValue(matjson::Value const& value, char const* key) {
        if (!value.isObject() || !value.contains(key))
            return {};
        auto result = value[key].asString();
        if (!result)
            return {};
        return result.unwrap();
    }

    static int idForType(std::string const& type) {
        if (type == "block") return 1;
        if (type == "spike") return 8;
        return 0;
    }

    static bool validScale(float s) {
        return s > 0.f && s <= 20.f;
    }

    // Lista dos objetos da IA, enviada junto de cada pedido.
    static std::string describe(LevelEditorLayer* editor) {
        auto list = matjson::Value::array();
        for (auto it = objects().begin(); it != objects().end();) {
            GameObject* object = it->second;
            if (!isAlive(editor, object)) {
                it = objects().erase(it);
                continue;
            }
            if (list.size() < 300) {
                list.push(matjson::makeObject({
                    {"object_id", it->first},
                    {"object_type", object->m_objectID == 8 ? "spike" : "block"},
                    {"x", object->getPositionX()},
                    {"y", object->getPositionY()},
                    {"rotation", object->getRotation()},
                    {"scale_x", object->getScaleX()},
                    {"scale_y", object->getScaleY()}
                }));
            }
            ++it;
        }
        return list.dump(matjson::NO_INDENTATION);
    }

    static int execute(LevelEditorLayer* editor, matjson::Value const& operations) {
        if (!editor || !editor->m_objects || !operations.isArray())
            return -1;

        int executed = 0;
        int total = std::min<int>(operations.size(), MAX_OPERATIONS);

        for (int i = 0; i < total; i++) {
            matjson::Value const& operation = operations[i];
            if (!operation.isObject())
                continue;

            std::string type = stringValue(operation, "operation");

            if (type == "create_object") {
                int gameID = idForType(stringValue(operation, "object_type"));
                if (!gameID)
                    continue;

                float x = number(operation, "x", 100.f);
                float y = number(operation, "y", 100.f);
                float rotation = number(operation, "rotation", 0.f);
                float scaleX = number(operation, "scale_x", 1.f);
                float scaleY = number(operation, "scale_y", 1.f);
                if (!validScale(scaleX) || !validScale(scaleY))
                    continue;

                // terceiro argumento = noUndo
                GameObject* object = editor->createObject(gameID, ccp(x, y), false);
                if (!object)
                    continue;

                editor->removeObjectFromSection(object);
                object->setRotation(rotation);
                object->setScaleX(scaleX);
                object->setScaleY(scaleY);
                object->updateStartValues();
                object->getObjectRect();
                object->calculateOrientedBox();
                editor->addToSection(object);

                objects()["tbr_" + std::to_string(s_nextID++)] = object;
                executed++;
            }
            else if (type == "modify_object" || type == "delete_object") {
                auto found = objects().find(stringValue(operation, "object_id"));
                if (found == objects().end())
                    continue;

                GameObject* object = found->second;
                if (!isAlive(editor, object)) {
                    objects().erase(found);
                    continue;
                }

                if (type == "delete_object") {
                    editor->removeObject(object, false);
                    objects().erase(found);
                    executed++;
                    continue;
                }

                if (!operation.contains("properties"))
                    continue;
                matjson::Value const& properties = operation["properties"];
                if (!properties.isObject())
                    continue;

                editor->removeObjectFromSection(object);

                if (properties.contains("x") || properties.contains("y")) {
                    CCPoint position = object->getPosition();
                    position.x = number(properties, "x", position.x);
                    position.y = number(properties, "y", position.y);
                    object->setPosition(position);
                    object->updateStartPos();
                }
                if (properties.contains("rotation"))
                    object->setRotation(number(properties, "rotation", object->getRotation()));

                float sx = number(properties, "scale_x", object->getScaleX());
                if (properties.contains("scale_x") && validScale(sx))
                    object->setScaleX(sx);
                float sy = number(properties, "scale_y", object->getScaleY());
                if (properties.contains("scale_y") && validScale(sy))
                    object->setScaleY(sy);

                object->updateStartValues();
                object->getObjectRect();
                object->calculateOrientedBox();
                editor->addToSection(object);
                executed++;
            }
        }
        return executed;
    }

    static int createLevel(matjson::Value const& operations) {
        if (!operations.isArray())
            return -1;

        // O primeiro trecho é o cabeçalho do nível, não um objeto.
        std::string levelData = "kA4,0;";
        int created = 0;
        int total = std::min<int>(operations.size(), MAX_OPERATIONS);

        for (int i = 0; i < total; i++) {
            matjson::Value const& op = operations[i];
            if (stringValue(op, "operation") != "create_object")
                continue;

            int gameID = idForType(stringValue(op, "object_type"));
            if (!gameID)
                continue;

            float sx = number(op, "scale_x", 1.f);
            float sy = number(op, "scale_y", 1.f);
            if (!validScale(sx) || !validScale(sy))
                continue;

            levelData += fmt::format(
                "1,{},2,{},3,{},6,{},128,{},129,{};",
                gameID,
                number(op, "x", 100.f), number(op, "y", 100.f),
                number(op, "rotation", 0.f), sx, sy
            );
            created++;
        }

        if (!created)
            return 0;

        auto* manager = GameLevelManager::get();
        if (!manager)
            return -1;
        auto* level = manager->createNewLevel();
        if (!level)
            return -1;

        level->m_levelName = "TBR AI Level";
        level->m_levelString = levelData;
        level->m_isEditable = true;
        level->m_hasBeenModified = true;
        manager->saveLevel(level);
        return created;
    }
}

namespace TBRApi {
    enum class Provider { Auto, OpenAI, Anthropic, Gemini, Ollama };

    static char const* name(Provider p) {
        switch (p) {
            case Provider::OpenAI: return "OPENAI";
            case Provider::Anthropic: return "ANTHROPIC";
            case Provider::Gemini: return "GEMINI";
            case Provider::Ollama: return "OLLAMA";
            default: return "AUTO";
        }
    }

    static std::string trim(std::string s) {
        auto space = [](unsigned char c) { return std::isspace(c) != 0; };
        while (!s.empty() && space(s.back())) s.pop_back();
        size_t start = 0;
        while (start < s.size() && space(s[start])) start++;
        return s.substr(start);
    }

    static bool has(std::string const& s, char const* part) {
        return s.find(part) != std::string::npos;
    }

    static bool endsWith(std::string const& s, std::string const& end) {
        return s.size() >= end.size() &&
            s.compare(s.size() - end.size(), end.size(), end) == 0;
    }

    static std::string hostOf(std::string const& url) {
        auto start = url.find("://");
        if (start == std::string::npos)
            return {};
        start += 3;
        auto authority = url.substr(start, url.find_first_of("/?#", start) - start);
        if (has(authority, "@"))
            return {};
        if (!authority.empty() && authority[0] == '[')
            return authority.substr(0, authority.find(']') + 1);
        return authority.substr(0, authority.find(':'));
    }

    // HTTP sem criptografia só para o próprio aparelho ou rede local.
    static bool isLocal(std::string const& host) {
        if (host == "localhost" || host == "[::1]")
            return true;
        if (host.find_first_not_of("0123456789.") != std::string::npos)
            return false;
        if (host.rfind("127.", 0) == 0 || host.rfind("10.", 0) == 0 ||
            host.rfind("192.168.", 0) == 0)
            return true;
        for (int i = 16; i <= 31; i++)
            if (host.rfind("172." + std::to_string(i) + ".", 0) == 0)
                return true;
        return false;
    }

    static bool safeUrl(std::string const& url) {
        auto host = hostOf(url);
        if (host.empty())
            return false;
        if (url.rfind("https://", 0) == 0)
            return true;
        return url.rfind("http://", 0) == 0 && isLocal(host);
    }

    static Provider detect(std::string const& url) {
        auto host = hostOf(url);
        if (has(url, "/chat/completions") || has(url, "/openai"))
            return Provider::OpenAI;
        if (host == "api.anthropic.com" || endsWith(url, "/messages"))
            return Provider::Anthropic;
        if (has(url, ":generateContent") || host == "generativelanguage.googleapis.com")
            return Provider::Gemini;
        if (has(url, "/api/chat") || (has(url, ":11434") && !has(url, "/v1")))
            return Provider::Ollama;
        return Provider::OpenAI;
    }

    static std::string endpoint(Provider p, std::string url, std::string model) {
        // URL com parâmetros (ex.: Azure) é usada exatamente como foi escrita.
        if (has(url, "?"))
            return url;
        while (!url.empty() && url.back() == '/')
            url.pop_back();

        switch (p) {
            case Provider::Anthropic:
                if (endsWith(url, "/messages")) return url;
                return url + (endsWith(url, "/v1") ? "/messages" : "/v1/messages");
            case Provider::Gemini:
                if (has(url, ":generateContent")) return url;
                if (model.rfind("models/", 0) == 0) model.erase(0, 7);
                if (endsWith(url, "googleapis.com")) url += "/v1beta";
                return url + "/models/" + model + ":generateContent";
            case Provider::Ollama:
                if (endsWith(url, "/api/chat")) return url;
                return url + (endsWith(url, "/api") ? "/chat" : "/api/chat");
            default:
                if (endsWith(url, "/chat/completions")) return url;
                return url + "/chat/completions";
        }
    }

    static matjson::Value message(char const* role, std::string const& text) {
        return matjson::makeObject({{"role", role}, {"content", text}});
    }

    // maxTokens == 0: usa o padrão do provedor.
    static matjson::Value payload(
        Provider p, std::string const& url, std::string const& model,
        std::string const& system, std::string const& user, int maxTokens
    ) {
        auto messages = matjson::Value::array();

        if (p == Provider::Gemini) {
            auto systemParts = matjson::Value::array();
            systemParts.push(matjson::makeObject({{"text", system}}));
            auto userParts = matjson::Value::array();
            userParts.push(matjson::makeObject({{"text", user}}));
            auto contents = matjson::Value::array();
            contents.push(matjson::makeObject({{"role", "user"}, {"parts", userParts}}));

            auto body = matjson::makeObject({
                {"systemInstruction", matjson::makeObject({{"parts", systemParts}})},
                {"contents", contents}
            });
            if (maxTokens > 0)
                body["generationConfig"] = matjson::makeObject({{"maxOutputTokens", maxTokens}});
            return body;
        }

        if (p == Provider::Anthropic) {
            messages.push(message("user", user));
            // max_tokens é obrigatório na Anthropic.
            return matjson::makeObject({
                {"model", model},
                {"system", system},
                {"messages", messages},
                {"max_tokens", maxTokens > 0 ? maxTokens : 4096}
            });
        }

        messages.push(message("system", system));
        messages.push(message("user", user));
        auto body = matjson::makeObject({{"model", model}, {"messages", messages}});

        if (p == Provider::Ollama) {
            body["stream"] = false;
            if (maxTokens > 0)
                body["options"] = matjson::makeObject({{"num_predict", maxTokens}});
        }
        else if (maxTokens > 0) {
            auto host = hostOf(url);
            bool newName = host == "api.openai.com" || endsWith(host, ".openai.azure.com");
            body[newName ? "max_completion_tokens" : "max_tokens"] = maxTokens;
        }
        return body;
    }

    static std::string joinText(matjson::Value const& parts) {
        std::string text;
        if (!parts.isArray())
            return text;
        for (size_t i = 0; i < parts.size(); i++) {
            matjson::Value const& part = parts[i];
            if (part.isObject() && part.contains("thought") &&
                part["thought"].asBool().unwrapOr(false))
                continue;
            text += TBRExecutor::stringValue(part, "text");
        }
        return text;
    }

    static std::string extract(Provider p, matjson::Value const& root, bool& truncated) {
        using TBRExecutor::stringValue;
        truncated = false;

        if (p == Provider::Anthropic) {
            truncated = stringValue(root, "stop_reason") == "max_tokens";
            return joinText(root["content"]);
        }
        if (p == Provider::Gemini) {
            matjson::Value const& candidates = root["candidates"];
            if (!candidates.isArray() || candidates.size() == 0)
                return {};
            matjson::Value const& first = candidates[0];
            truncated = stringValue(first, "finishReason") == "MAX_TOKENS";
            return joinText(first["content"]["parts"]);
        }
        if (p == Provider::Ollama) {
            truncated = stringValue(root, "done_reason") == "length";
            return stringValue(root["message"], "content");
        }

        matjson::Value const& choices = root["choices"];
        if (!choices.isArray() || choices.size() == 0)
            return {};
        matjson::Value const& first = choices[0];
        truncated = stringValue(first, "finish_reason") == "length";
        matjson::Value const& content = first["message"]["content"];
        if (content.isArray())
            return joinText(content);
        return stringValue(first["message"], "content");
    }

    // Aceita JSON puro, cercado por ``` ou com texto em volta.
    static std::string jsonPart(std::string const& answer) {
        auto end = answer.find("</think>");
        auto text = end == std::string::npos ? answer : answer.substr(end + 8);
        auto first = text.find('{');
        auto last = text.rfind('}');
        if (first == std::string::npos || last == std::string::npos || last < first)
            return text;
        return text.substr(first, last - first + 1);
    }
}

static char const* const FORMAT_RULES = R"(

OUTPUT RULES (they override any conflicting format above):
Reply with ONE JSON object only, no markdown:
{"type":"response","message":"text","operations":[]}
Operations (max 100):
{"operation":"create_object","object_type":"block"|"spike","x":0,"y":0,"rotation":0,"scale_x":1,"scale_y":1}
{"operation":"modify_object","object_id":"tbr_1","properties":{"x":0,"y":0,"rotation":0,"scale_x":1,"scale_y":1}}
{"operation":"delete_object","object_id":"tbr_1"}
Scales must be > 0 and <= 20. Only modify or delete IDs from this list of existing objects:
)";

// A chave fica só na memória e some quando o jogo fecha.
static std::string s_sessionKey;

class ChatGPTPopup : public geode::Popup {
protected:
    TextInput* m_apiURL = nullptr;
    TextInput* m_apiKey = nullptr;
    TextInput* m_model = nullptr;
    TextInput* m_maxTokens = nullptr;
    TextInput* m_header = nullptr;
    TextInput* m_message = nullptr;
    LevelEditorLayer* m_editor = nullptr;
    CCLabelBMFont* m_status = nullptr;
    ButtonSprite* m_providerSprite = nullptr;
    TBRApi::Provider m_provider = TBRApi::Provider::Auto;

    async::TaskHolder<web::WebResponse> m_request;
    bool m_waiting = false;

    TextInput* addInput(float x, float y, float width, char const* hint, std::string const& value) {
        auto input = TextInput::create(width, hint, "chatFont.fnt");
        input->setCommonFilter(CommonFilter::Any);
        input->setMaxCharCount(4096);
        input->setString(value);
        input->setPosition(ccp(x, y));
        m_mainLayer->addChild(input);
        return input;
    }

    CCMenuItemSpriteExtra* addButton(ButtonSprite* sprite, float x, float y, SEL_MenuHandler handler) {
        sprite->setScale(0.55f);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, handler);
        auto menu = CCMenu::create();
        menu->setPosition(ccp(x, y));
        menu->addChild(button);
        m_mainLayer->addChild(menu);
        return button;
    }

    bool init(LevelEditorLayer* editor) {
        if (!Popup::init(420.f, 290.f))
            return false;
        m_editor = editor;
        setTitle("CHATGPTController");

        auto saved = [](char const* key, std::string const& fallback) {
            return Mod::get()->getSavedValue<std::string>(key, fallback);
        };

        int provider = Mod::get()->getSavedValue<int>("provider", 0);
        m_provider = static_cast<TBRApi::Provider>(std::clamp(provider, 0, 4));

        m_status = CCLabelBMFont::create("READY", "bigFont.fnt");
        m_status->setScale(0.35f);
        m_status->setColor({100, 255, 100});
        m_status->setPosition(ccp(210.f, 247.f));
        m_mainLayer->addChild(m_status);

        m_apiURL = addInput(185.f, 218.f, 320.f, "API URL", saved("url",
            "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"));
        m_apiKey = addInput(185.f, 183.f, 320.f, "API Key / Token", s_sessionKey);
        m_apiKey->setPasswordMode(true);
        m_model = addInput(185.f, 148.f, 320.f, "Model", saved("model", "gemini-3.8-flash"));

        addButton(ButtonSprite::create("COLAR"), 385.f, 218.f, menu_selector(ChatGPTPopup::onPasteURL));
        addButton(ButtonSprite::create("COLAR"), 385.f, 183.f, menu_selector(ChatGPTPopup::onPasteKey));
        addButton(ButtonSprite::create("COLAR"), 385.f, 148.f, menu_selector(ChatGPTPopup::onPasteModel));

        m_maxTokens = addInput(110.f, 113.f, 170.f, "Max tokens (0 = auto)", saved("max-tokens", "0"));
        m_maxTokens->setCommonFilter(CommonFilter::Uint);
        m_maxTokens->setMaxCharCount(7);

        m_providerSprite = ButtonSprite::create(TBRApi::name(m_provider));
        addButton(m_providerSprite, 305.f, 113.f, menu_selector(ChatGPTPopup::onProvider));

        m_header = addInput(210.f, 78.f, 370.f, "Header extra opcional (Nome: valor)", "");
        m_message = addInput(210.f, 45.f, 370.f, "Write your command...", "");

        addButton(ButtonSprite::create("SEND"), 210.f, 17.f, menu_selector(ChatGPTPopup::onSend));
        return true;
    }

    void paste(TextInput* input) {
        input->setString(TBRApi::trim(geode::utils::clipboard::read()));
    }
    void onPasteURL(CCObject*) { paste(m_apiURL); }
    void onPasteKey(CCObject*) { paste(m_apiKey); }
    void onPasteModel(CCObject*) { paste(m_model); }

    void onProvider(CCObject*) {
        m_provider = static_cast<TBRApi::Provider>((static_cast<int>(m_provider) + 1) % 5);
        m_providerSprite->setString(TBRApi::name(m_provider));
    }

    void setStatus(char const* text, ccColor3B color) {
        m_status->setString(text);
        m_status->setColor(color);
    }

    void fail(char const* status, std::string text) {
        setStatus(status, {255, 80, 80});
        // Não mostra a chave caso o servidor a devolva no erro.
        if (!s_sessionKey.empty()) {
            size_t at = 0;
            while ((at = text.find(s_sessionKey, at)) != std::string::npos) {
                text.replace(at, s_sessionKey.size(), "***");
                at += 3;
            }
        }
        if (text.size() > 500)
            text = text.substr(0, 500) + "...";
        FLAlertLayer::create("ERROR", text, "OK")->show();
    }

    void processResponse(std::string const& answer) {
        auto parsed = matjson::parse(TBRApi::jsonPart(answer));
        if (!parsed)
            return fail("INVALID JSON", "The AI response was not valid JSON.");

        auto root = parsed.unwrap();
        if (!root.isObject() || TBRExecutor::stringValue(root, "type") != "response")
            return fail("INVALID FORMAT", "The JSON response has an invalid format.");

        int executed = 0;
        size_t requested = 0;
        if (root.contains("operations")) {
            auto operations = root["operations"];
            if (!operations.isArray())
                return fail("INVALID FORMAT", "\"operations\" must be an array.");
            requested = operations.size();

            if (requested > 0) {
                executed = m_editor
                    ? TBRExecutor::execute(m_editor, operations)
                    : TBRExecutor::createLevel(operations);
                if (executed < 0 || (!m_editor && executed == 0))
                    return fail("EXECUTION ERROR", "No valid operation could be applied.");
            }
        }

        auto result = TBRExecutor::stringValue(root, "message");
        if (result.empty())
            result = "Response received.";
        result += fmt::format("\n\nApplied: {} of {}", executed, requested);
        if (requested > TBRExecutor::MAX_OPERATIONS)
            result += fmt::format("\nLimit: {} per request.", TBRExecutor::MAX_OPERATIONS);

        setStatus(!m_editor && executed > 0 ? "LEVEL SAVED" : "RESPONSE RECEIVED", {100, 255, 100});
        FLAlertLayer::create("CHATGPT", result, "OK")->show();
    }

public:
    static ChatGPTPopup* create(LevelEditorLayer* editor = nullptr) {
        auto ret = new ChatGPTPopup();
        if (ret->init(editor)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    void onSend(CCObject*) {
        using TBRApi::Provider;
        if (m_waiting)
            return setStatus("REQUEST IN PROGRESS", {255, 220, 80});

        std::string url = TBRApi::trim(std::string(m_apiURL->getString()));
        std::string key = TBRApi::trim(std::string(m_apiKey->getString()));
        std::string model = TBRApi::trim(std::string(m_model->getString()));
        std::string header = TBRApi::trim(std::string(m_header->getString()));
        std::string command = TBRApi::trim(std::string(m_message->getString()));
        std::string tokens(m_maxTokens->getString());
        s_sessionKey = key;

        if (url.empty() || model.empty() || command.empty())
            return fail("MISSING DATA", "API URL, model and message are required.");
        if (!TBRApi::safeUrl(url))
            return fail("INVALID URL", "Use HTTPS. HTTP is allowed only for local addresses.");
        if (key.empty() && header.empty() && !TBRApi::isLocal(TBRApi::hostOf(url)))
            return fail("MISSING KEY", "Enter your API Key or an authentication header.");

        int maxTokens = geode::utils::numFromString<int>(tokens).unwrapOr(0);

        Mod::get()->setSavedValue<std::string>("url", url);
        Mod::get()->setSavedValue<std::string>("model", model);
        Mod::get()->setSavedValue<std::string>("max-tokens", tokens);
        Mod::get()->setSavedValue<int>("provider", static_cast<int>(m_provider));

        auto provider = m_provider == Provider::Auto ? TBRApi::detect(url) : m_provider;

        std::string system = std::string(ChatGPTController::SYSTEM_PROMPT) + FORMAT_RULES +
            (m_editor ? TBRExecutor::describe(m_editor)
                      : std::string("[] (no editor open: only create_object works)"));

        web::WebRequest request;
        request.header("Content-Type", "application/json");

        if (provider == Provider::Anthropic)
            request.header("anthropic-version", "2023-06-01");

        if (!key.empty()) {
            if (provider == Provider::Anthropic)
                request.header("x-api-key", key);
            else if (provider == Provider::Gemini)
                request.header("x-goog-api-key", key);
            else if (TBRApi::endsWith(TBRApi::hostOf(url), ".openai.azure.com"))
                request.header("api-key", key);
            else
                request.header("Authorization", "Bearer " + key);
        }

        if (!header.empty()) {
            auto colon = header.find(':');
            if (colon == std::string::npos || colon == 0)
                return fail("INVALID HEADER", "Use the format Name: value");
            request.header(
                TBRApi::trim(header.substr(0, colon)),
                TBRApi::trim(header.substr(colon + 1))
            );
        }

        request.timeout(asp::Duration::fromSecs(120));
        request.bodyJSON(TBRApi::payload(provider, url, model, system, command, maxTokens));

        m_waiting = true;
        setStatus("SENDING REQUEST...", {255, 220, 80});

        // Fechar o popup cancela o pedido.
        m_request.spawn(
            "CHATGPTController API Request",
            request.post(TBRApi::endpoint(provider, url, model)),
            [this, provider](web::WebResponse response) {
                m_waiting = false;

                if (!response.ok()) {
                    auto body = response.string();
                    std::string text = body ? body.unwrap() : std::string();
                    if (text.empty())
                        text = std::string(response.errorMessage());
                    return fail("REQUEST FAILED",
                        fmt::format("HTTP {}\n{}", response.code(), text));
                }

                auto json = response.json();
                if (!json)
                    return fail("INVALID RESPONSE", "The server returned invalid JSON.");

                bool truncated = false;
                auto content = TBRApi::extract(provider, json.unwrap(), truncated);

                // Resposta cortada nunca é executada pela metade.
                if (truncated)
                    return fail("TOKEN LIMIT", "Response cut off. Raise Max tokens or ask for less.");
                if (content.empty())
                    return fail("EMPTY RESPONSE", "No text found. Check the provider and model.");

                processResponse(content);
            }
        );
    }
};

class $modify(ChatGPTMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init())
            return false;

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("CHATGPT"), this,
            menu_selector(ChatGPTMenuLayer::onChatGPT)
        );
        button->setScale(0.65f);

        auto menu = CCMenu::create();
        menu->addChild(button);
        menu->setPosition(ccp(winSize.width - 75.f, winSize.height - 35.f));
        menu->setID("tbr-chatgpt-menu"_spr);
        addChild(menu, 100);
        return true;
    }

    void onChatGPT(CCObject*) {
        if (auto popup = ChatGPTPopup::create())
            popup->show();
    }
};

class $modify(ChatGPTEditorUI, EditorUI) {
    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer))
            return false;

        // Todo editor novo começa sem IDs antigos.
        TBRExecutor::reset();

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("CHATGPT"), this,
            menu_selector(ChatGPTEditorUI::onChatGPT)
        );
        button->setScale(0.55f);

        auto menu = CCMenu::create();
        menu->addChild(button);
        menu->setPosition(ccp(65.f, winSize.height - 45.f));
        menu->setID("tbr-chatgpt-editor-menu"_spr);
        addChild(menu, 999);
        return true;
    }

    void onChatGPT(CCObject*) {
        if (auto popup = ChatGPTPopup::create(m_editorLayer))
            popup->show();
    }
};
