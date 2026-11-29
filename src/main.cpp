#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/utils/web.hpp>

#if __has_include("system_prompt.hpp")
#include "system_prompt.hpp"
#define TBR_HAS_SYSTEM_PROMPT 1
#else
#define TBR_HAS_SYSTEM_PROMPT 0
#endif

using namespace geode::prelude;

static const char* DEFAULT_SYSTEM_PROMPT = R"PROMPT(
You are CHATGPTController, an AI assistant specialized in Geometry Dash.
Help the user create and modify Geometry Dash levels.
Understand natural language commands and respond with clear, useful instructions.
When generating level operations, return valid JSON.
Do not claim that an operation was executed unless the game actually executed it.
)PROMPT";

class ChatGPTPopup : public geode::Popup {
protected:
    CCTextInputNode* m_apiURL = nullptr;
    CCTextInputNode* m_apiKey = nullptr;
    CCTextInputNode* m_model = nullptr;
    CCTextInputNode* m_message = nullptr;
    CCLabelBMFont* m_status = nullptr;

    TaskHolder<web::WebResponse> m_request;

    bool init() {
        if (!Popup::init(360.f, 270.f))
            return false;

        this->setTitle("CHATGPTController");

        auto title = CCLabelBMFont::create(
            "AI CONFIGURATION",
            "goldFont.fnt"
        );
        title->setScale(0.45f);
        title->setPosition(ccp(180.f, 225.f));
        m_mainLayer->addChild(title);

        m_apiURL = CCTextInputNode::create(
            310.f, 30.f, "API URL", "bigFont.fnt"
        );
        m_apiURL->setAllowedChars(
            getCommonFilterAllowedChars(CommonFilter::Any)
        );
        m_apiURL->setString("https://api.groq.com/openai/v1");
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
        m_model->setString("openai/gpt-oss-120b");
        m_model->setPosition(ccp(180.f, 110.f));
        m_mainLayer->addChild(m_model);

        auto chatTitle = CCLabelBMFont::create(
            "MESSAGE",
            "goldFont.fnt"
        );
        chatTitle->setScale(0.4f);
        chatTitle->setPosition(ccp(180.f, 80.f));
        m_mainLayer->addChild(chatTitle);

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

        m_status = CCLabelBMFont::create(
            "READY",
            "bigFont.fnt"
        );
        m_status->setScale(0.35f);
        m_status->setColor({100, 255, 100});
        m_status->setPosition(ccp(180.f, 250.f));
        m_mainLayer->addChild(m_status);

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

public:
    static ChatGPTPopup* create() {
        auto ret = new ChatGPTPopup();

        if (ret && ret->init()) {
            ret->autorelease();
            return ret;
        }

        CC_SAFE_DELETE(ret);
        return nullptr;
    }

    void onSend(CCObject*) {
        std::string url = m_apiURL->getString();
        std::string key = m_apiKey->getString();
        std::string model = m_model->getString();
        std::string message = m_message->getString();

        if (key.empty()) {
            FLAlertLayer::create(
                "CHATGPTController",
                "Enter your API Key first.",
                "OK"
            )->show();
            return;
        }

        if (message.empty()) {
            FLAlertLayer::create(
                "CHATGPTController",
                "Enter a message first.",
                "OK"
            )->show();
            return;
        }

        if (url.empty() || model.empty()) {
            FLAlertLayer::create(
                "CHATGPTController",
                "API URL and model are required.",
                "OK"
            )->show();
            return;
        }

        setStatus("SENDING REQUEST...", {255, 220, 80});

        std::string systemPrompt = DEFAULT_SYSTEM_PROMPT;

#if TBR_HAS_SYSTEM_PROMPT
        systemPrompt = ChatGPTController::SYSTEM_PROMPT;
#endif

        matjson::Value messages = matjson::Value::array();

        messages.push(matjson::makeObject({
            {"role", "system"},
            {"content", systemPrompt}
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

        request.header("Content-Type", "application/json");
        request.header("Authorization", "Bearer " + key);
        request.timeout(std::chrono::seconds(90));
        request.bodyJSON(payload);

        auto future = request.post(getEndpoint(url));

        m_request.spawn(
            "CHATGPTController API Request",
            std::move(future),
            [this](web::WebResponse response) {
                if (!response.ok()) {
                    setStatus("REQUEST FAILED", {255, 80, 80});

                    auto body = response.string();
                    std::string errorText =
                        body ? body.unwrap() :
                        std::string(response.errorMessage());

                    if (errorText.empty())
                        errorText = "HTTP error: " +
                            std::to_string(response.code());

                    FLAlertLayer::create(
                        "API ERROR",
                        errorText.c_str(),
                        "OK"
                    )->show();

                    return;
                }

                auto json = response.json();

                if (!json) {
                    setStatus("INVALID RESPONSE", {255, 80, 80});

                    FLAlertLayer::create(
                        "API ERROR",
                        "The server returned invalid JSON.",
                        "OK"
                    )->show();

                    return;
                }

                auto content = json.unwrap()
                    ["choices"][0]["message"]["content"]
                    .asString();

                if (!content) {
                    setStatus("EMPTY RESPONSE", {255, 80, 80});

                    FLAlertLayer::create(
                        "API ERROR",
                        "The response did not contain message content.",
                        "OK"
                    )->show();

                    return;
                }

                std::string answer = content.unwrap();

                setStatus("RESPONSE RECEIVED", {100, 255, 100});

                FLAlertLayer::create(
                    "CHATGPT",
                    answer.c_str(),
                    "OK"
                )->show();

                log::info("CHATGPTController received an API response.");
            }
        );
    }
};

class $modify(ChatGPTMenuLayer, MenuLayer) {

    bool init() {
        if (!MenuLayer::init())
            return false;

        auto winSize = CCDirector::sharedDirector()->getWinSize();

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
        this->addChild(menu, 100);

        log::info("CHATGPTController loaded");

        return true;
    }

    void onChatGPT(CCObject*) {
        auto popup = ChatGPTPopup::create();

        if (popup)
            popup->show();
    }
};
