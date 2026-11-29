#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <arc/prelude.hpp>

#include <unordered_map>
#include <string>
#include <cmath>
#include <chrono>

#include "system_prompt.hpp"

using namespace geode::prelude;

namespace TBRExecutor {
    static LevelEditorLayer* s_editor = nullptr;
    static std::unordered_map<std::string, GameObject*> s_objects;
    static unsigned int s_nextID = 1;

    static void prepare(LevelEditorLayer* editor) {
        if (s_editor != editor) {
            s_editor = editor;
            s_objects.clear();
            s_nextID = 1;
        }
    }

    static bool isAlive(LevelEditorLayer* editor, GameObject* target) {
        if (!editor || !editor->m_objects || !target)
            return false;

        for (auto* object : CCArrayExt<GameObject*>(editor->m_objects)) {
            if (object == target)
                return true;
        }

        return false;
    }

    static float number(
        matjson::Value const& value,
        char const* key,
        float fallback
    ) {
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

    static std::string stringValue(
        matjson::Value const& value,
        char const* key
    ) {
        if (!value.isObject() || !value.contains(key))
            return {};

        auto result = value[key].asString();

        if (!result)
            return {};

        return result.unwrap();
    }

    static int execute(
        LevelEditorLayer* editor,
        matjson::Value const& root
    ) {
        if (!editor || !editor->m_objects)
            return -1;

        prepare(editor);

        if (!root.isObject() || !root.contains("operations"))
            return -2;

        auto operations = root["operations"];

        if (!operations.isArray())
            return -2;

        int executed = 0;
        int total = static_cast<int>(operations.size());

        if (total > 100)
            total = 100;

        for (int i = 0; i < total; i++) {
            auto operation = operations[i];

            if (!operation.isObject())
                continue;

            std::string type = stringValue(operation, "operation");

            if (type == "create_object") {
                std::string objectType =
                    stringValue(operation, "object_type");

                int objectID = 0;

                if (objectType == "block")
                    objectID = 1;
                else if (objectType == "spike")
                    objectID = 8;
                else
                    continue;

                float x = number(operation, "x", 100.f);
                float y = number(operation, "y", 100.f);
                float rotation = number(operation, "rotation", 0.f);
                float scaleX = number(operation, "scale_x", 1.f);
                float scaleY = number(operation, "scale_y", 1.f);

                if (scaleX <= 0.f || scaleY <= 0.f ||
                    scaleX > 20.f || scaleY > 20.f)
                    continue;

                GameObject* object = editor->createObject(
                    objectID,
                    ccp(x, y),
                    true
                );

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

                std::string localID =
                    "tbr_" + std::to_string(s_nextID++);

                s_objects[localID] = object;

                log::info(
                    "Created {} with ID {}",
                    objectType,
                    localID
                );

                executed++;
            }

            else if (
                type == "modify_object" ||
                type == "delete_object"
            ) {
                std::string objectID =
                    stringValue(operation, "object_id");

                if (objectID.empty())
                    continue;

                auto found = s_objects.find(objectID);

                if (found == s_objects.end())
                    continue;

                GameObject* object = found->second;

                if (!isAlive(editor, object)) {
                    s_objects.erase(found);
                    continue;
                }

                if (type == "delete_object") {
                    editor->removeObject(object, true);
                    s_objects.erase(found);
                    executed++;
                    continue;
                }

                if (!operation.contains("properties"))
                    continue;

                auto properties = operation["properties"];

                if (!properties.isObject())
                    continue;

                editor->removeObjectFromSection(object);

                if (properties.contains("x") ||
                    properties.contains("y")) {
                    CCPoint position = object->getPosition();

                    position.x = number(
                        properties, "x", position.x
                    );

                    position.y = number(
                        properties, "y", position.y
                    );

                    object->setPosition(position);
                    object->updateStartPos();
                }

                if (properties.contains("rotation")) {
                    object->setRotation(
                        number(
                            properties,
                            "rotation",
                            object->getRotation()
                        )
                    );
                }

                if (properties.contains("scale_x")) {
                    float scale = number(
                        properties,
                        "scale_x",
                        object->getScaleX()
                    );

                    if (scale > 0.f && scale <= 20.f)
                        object->setScaleX(scale);
                }

                if (properties.contains("scale_y")) {
                    float scale = number(
                        properties,
                        "scale_y",
                        object->getScaleY()
                    );

                    if (scale > 0.f && scale <= 20.f)
                        object->setScaleY(scale);
                }

                object->updateStartValues();
                object->getObjectRect();
                object->calculateOrientedBox();

                editor->addToSection(object);

                executed++;
            }
        }

        return executed;
    }
}

class ChatGPTPopup : public geode::Popup {
protected:
    CCTextInputNode* m_apiURL = nullptr;
    CCTextInputNode* m_apiKey = nullptr;
    CCTextInputNode* m_model = nullptr;
    CCTextInputNode* m_message = nullptr;
    LevelEditorLayer* m_editor = nullptr;
    CCLabelBMFont* m_status = nullptr;

    TaskHolder<web::WebResponse> m_request;
    TaskHolder<void> m_watchdog;
    bool m_waiting = false;

    bool init() {
        if (!Popup::init(360.f, 290.f))
            return false;

        setTitle("CHATGPTController");

        auto title = CCLabelBMFont::create(
            "AI CONFIGURATION",
            "goldFont.fnt"
        );
        title->setScale(0.45f);
        title->setPosition(ccp(180.f, 245.f));
        m_mainLayer->addChild(title);

        m_status = CCLabelBMFont::create(
            "READY",
            "bigFont.fnt"
        );
        m_status->setScale(0.35f);
        m_status->setColor({100, 255, 100});
        m_status->setPosition(ccp(180.f, 225.f));
        m_mainLayer->addChild(m_status);

        m_apiURL = CCTextInputNode::create(
            310.f, 30.f, "API URL", "bigFont.fnt"
        );
        m_apiURL->setAllowedChars(
            getCommonFilterAllowedChars(CommonFilter::Any)
        );
        m_apiURL->setString(
            "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"
        );
        m_apiURL->setPosition(ccp(180.f, 190.f));
        m_mainLayer->addChild(m_apiURL);

        m_apiKey = CCTextInputNode::create(
            310.f, 30.f, "API Key", "bigFont.fnt"
        );
        m_apiKey->setAllowedChars(
            getCommonFilterAllowedChars(CommonFilter::Any)
        );
        m_apiKey->setPosition(ccp(180.f, 150.f));
        m_mainLayer->addChild(m_apiKey);

        m_model = CCTextInputNode::create(
            310.f, 30.f, "Model", "bigFont.fnt"
        );
        m_model->setAllowedChars(
            getCommonFilterAllowedChars(CommonFilter::Any)
        );
        m_model->setString("gemini-3.8-flash");
        m_model->setPosition(ccp(180.f, 110.f));
        m_mainLayer->addChild(m_model);

        auto messageTitle = CCLabelBMFont::create(
            "MESSAGE",
            "goldFont.fnt"
        );
        messageTitle->setScale(0.4f);
        messageTitle->setPosition(ccp(180.f, 80.f));
        m_mainLayer->addChild(messageTitle);

        m_message = CCTextInputNode::create(
            310.f, 30.f, "Write your command...", "bigFont.fnt"
        );
        m_message->setAllowedChars(
            getCommonFilterAllowedChars(CommonFilter::Any)
        );
        m_message->setPosition(ccp(180.f, 48.f));
        m_mainLayer->addChild(m_message);

        auto sendLabel = CCLabelBMFont::create(
            "SEND",
            "goldFont.fnt"
        );

        auto sendButton = CCMenuItemLabel::create(
            sendLabel,
            this,
            menu_selector(ChatGPTPopup::onSend)
        );

        sendButton->setScale(0.65f);

        auto menu = CCMenu::create();
        menu->addChild(sendButton);
        menu->setPosition(ccp(180.f, 15.f));
        m_mainLayer->addChild(menu);

        return true;
    }

    void setStatus(const char* text, ccColor3B color) {
        if (!m_status)
            return;

        m_status->setString(text);
        m_status->setColor(color);
    }

    std::string getEndpoint(std::string url) {
        while (!url.empty() && url.back() == '/')
            url.pop_back();

        const std::string endpoint = "/chat/completions";

        if (url.size() >= endpoint.size() &&
            url.compare(
                url.size() - endpoint.size(),
                endpoint.size(),
                endpoint
            ) == 0) {
            return url;
        }

        return url + endpoint;
    }

    void showError(const char* title, const char* message) {
        FLAlertLayer::create(title, message, "OK")->show();
    }

    void processResponse(std::string const& answer) {
        auto parsed = matjson::parse(answer);

        if (!parsed) {
            setStatus("INVALID JSON", {255, 80, 80});
            showError(
                "CHATGPT",
                "The AI response was not valid JSON."
            );
            return;
        }

        auto root = parsed.unwrap();

        if (!root.isObject() || !root.contains("type")) {
            setStatus("INVALID FORMAT", {255, 80, 80});
            showError(
                "CHATGPT",
                "The JSON response has an invalid format."
            );
            return;
        }

        std::string responseType =
            TBRExecutor::stringValue(root, "type");

        std::string message =
            TBRExecutor::stringValue(root, "message");

        if (responseType != "response") {
            setStatus("INVALID TYPE", {255, 80, 80});
            showError(
                "CHATGPT",
                "The AI returned an unsupported response type."
            );
            return;
        }

        int executed = 0;

        if (root.contains("operations")) {
            auto* editor = m_editor;

            if (editor) {
                executed = TBRExecutor::execute(editor, root);

                if (executed < 0) {
                    setStatus("EXECUTION ERROR", {255, 80, 80});
                    showError(
                        "EXECUTOR",
                        "The operation list could not be processed."
                    );
                    return;
                }
            }
            else {
                setStatus("OPEN THE EDITOR", {255, 220, 80});
                showError(
                    "CHATGPTController",
                    "Open a level in the editor before executing operations."
                );
                return;
            }
        }

        setStatus("RESPONSE RECEIVED", {100, 255, 100});

        std::string result = message;

        if (result.empty())
            result = "Response received.";

        result += "\n\nExecuted operations: ";
        result += std::to_string(executed);

        FLAlertLayer::create(
            "CHATGPT",
            result.c_str(),
            "OK"
        )->show();

        log::info(
            "CHATGPTController executed {} operations",
            executed
        );
    }

public:
    static ChatGPTPopup* create(LevelEditorLayer* editor = nullptr) {
        auto ret = new ChatGPTPopup();
        if (ret) ret->m_editor = editor;

        if (ret && ret->init()) {
            ret->autorelease();
            return ret;
        }

        CC_SAFE_DELETE(ret);
        return nullptr;
    }

    void onSend(CCObject*) {
        if (m_waiting) {
            setStatus("REQUEST IN PROGRESS", {255, 220, 80});
            return;
        }
        std::string url = m_apiURL->getString();
        std::string key = m_apiKey->getString();
        std::string model = m_model->getString();
        std::string message = m_message->getString();

        if (key.empty()) {
            showError(
                "CHATGPTController",
                "Enter your API Key first."
            );
            return;
        }

        if (message.empty()) {
            showError(
                "CHATGPTController",
                "Enter a message first."
            );
            return;
        }

        if (url.empty() || model.empty()) {
            showError(
                "CHATGPTController",
                "API URL and model are required."
            );
            return;
        }

        setStatus("SENDING REQUEST...", {255, 220, 80});

        matjson::Value messages = matjson::Value::array();

        messages.push(matjson::makeObject({
            {"role", "system"},
            {"content", ChatGPTController::SYSTEM_PROMPT}
        }));

        messages.push(matjson::makeObject({
            {"role", "user"},
            {"content", message}
        }));

        matjson::Value payload = matjson::makeObject({
            {"model", model},
            {"messages", messages},
            {"temperature", 0.2}
        });

        web::WebRequest request;

        request.header(
            "Content-Type",
            "application/json"
        );

        request.header(
            "Authorization",
            "Bearer " + key
        );

        request.timeout(asp::Duration(90, 0));
        request.bodyJSON(payload);

        auto future = request.post(getEndpoint(url));

        m_waiting = true;

        m_watchdog.spawn(
            "CHATGPTController Request Timeout",
            arc::sleepFor(asp::Duration::fromSecs(100)),
            [this]() {
                if (!m_waiting)
                    return;

                m_waiting = false;
                m_request.cancel();
                setStatus("REQUEST TIMEOUT", {255, 80, 80});
                showError(
                    "CHATGPTController",
                    "No response received after 100 seconds. Try again."
                );
            }
        );

        m_request.spawn(
            "CHATGPTController API Request",
            std::move(future),
            [this](web::WebResponse response) {
                m_waiting = false;
                m_watchdog.cancel();
                if (!response.ok()) {
                    setStatus(
                        "REQUEST FAILED",
                        {255, 80, 80}
                    );

                    auto body = response.string();

                    std::string errorText =
                        body ? body.unwrap() :
                        std::string(response.errorMessage());

                    if (errorText.empty()) {
                        errorText =
                            "HTTP error: " +
                            std::to_string(response.code());
                    }

                    FLAlertLayer::create(
                        "API ERROR",
                        errorText.c_str(),
                        "OK"
                    )->show();

                    return;
                }

                auto json = response.json();

                if (!json) {
                    setStatus(
                        "INVALID RESPONSE",
                        {255, 80, 80}
                    );

                    showError(
                        "API ERROR",
                        "The server returned invalid JSON."
                    );
                    return;
                }

                auto responseJSON = json.unwrap();

                auto content = responseJSON["choices"][0]
                    ["message"]["content"].asString();

                if (!content) {
                    setStatus(
                        "EMPTY RESPONSE",
                        {255, 80, 80}
                    );

                    showError(
                        "API ERROR",
                        "The response did not contain message content."
                    );
                    return;
                }

                processResponse(content.unwrap());
            }
        );
    }
};

class $modify(ChatGPTMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init())
            return false;

        auto winSize =
            CCDirector::sharedDirector()->getWinSize();

        auto label = CCLabelBMFont::create(
            "CHATGPT",
            "goldFont.fnt"
        );

        if (!label)
            return true;

        auto button = CCMenuItemLabel::create(
            label,
            this,
            menu_selector(ChatGPTMenuLayer::onChatGPT)
        );

        if (!button)
            return true;

        button->setScale(0.65f);

        auto menu = CCMenu::create();

        if (!menu)
            return true;

        menu->addChild(button);
        menu->setPosition(
            ccp(winSize.width - 75.f, winSize.height - 35.f)
        );

        menu->setID("tbr-chatgpt-menu");
        addChild(menu, 100);

        log::info("CHATGPTController loaded");

        return true;
    }

    void onChatGPT(CCObject*) {
        auto popup = ChatGPTPopup::create();

        if (popup)
            popup->show();
    }
};

class $modify(ChatGPTEditorUI, EditorUI) {
    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer))
            return false;

        if (!editorLayer)
            return true;

        TBRExecutor::prepare(editorLayer);

        auto winSize =
            CCDirector::sharedDirector()->getWinSize();

        auto label = CCLabelBMFont::create(
            "CHATGPT",
            "goldFont.fnt"
        );

        if (!label)
            return true;

        auto button = CCMenuItemLabel::create(
            label,
            this,
            menu_selector(ChatGPTEditorUI::onChatGPT)
        );

        if (!button)
            return true;

        button->setScale(0.55f);

        auto menu = CCMenu::create();

        if (!menu)
            return true;

        menu->addChild(button);
        menu->setPosition(
            ccp(65.f, winSize.height - 45.f)
        );

        menu->setID("tbr-chatgpt-editor-menu");
        addChild(menu, 999);

        return true;
    }

    void onChatGPT(CCObject*) {
        auto popup = ChatGPTPopup::create(TBRExecutor::s_editor);

        if (popup)
            popup->show();
    }
};
