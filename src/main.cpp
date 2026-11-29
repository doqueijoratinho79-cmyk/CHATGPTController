#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>

using namespace geode::prelude;

static constexpr const char* ALLOWED_CHARS =
    "abcdefghijklmnopqrstuvwxyz"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "0123456789"
    " :/\\._-~?&=%+@#$!,;()[]{}'";

class ChatGPTPopup : public geode::Popup {
protected:
    CCTextInputNode* m_apiURL = nullptr;
    CCTextInputNode* m_apiKey = nullptr;
    CCTextInputNode* m_model = nullptr;
    CCTextInputNode* m_message = nullptr;
    CCLabelBMFont* m_status = nullptr;

    bool init() {
        if (!Popup::init(360.f, 270.f))
            return false;

        this->setTitle("CHATGPTController");

        auto title = CCLabelBMFont::create(
            "OPENAI CONFIGURATION",
            "goldFont.fnt"
        );
        title->setScale(0.45f);
        title->setPosition(ccp(180.f, 225.f));
        m_mainLayer->addChild(title);

        m_apiURL = CCTextInputNode::create(
            310.f, 30.f, "API URL", "bigFont.fnt"
        );
        m_apiURL->setAllowedChars(ALLOWED_CHARS);
        m_apiURL->setString("https://api.groq.com/openai/v1");
        m_apiURL->setPosition(ccp(180.f, 190.f));
        m_mainLayer->addChild(m_apiURL);

        m_apiKey = CCTextInputNode::create(
            310.f, 30.f, "API Key", "bigFont.fnt"
        );
        m_apiKey->setAllowedChars(ALLOWED_CHARS);
        m_apiKey->setPosition(ccp(180.f, 150.f));
        m_mainLayer->addChild(m_apiKey);

        m_model = CCTextInputNode::create(
            310.f, 30.f, "Model", "bigFont.fnt"
        );
        m_model->setAllowedChars(ALLOWED_CHARS);
        m_model->setString("openai/gpt-oss-120b");
        m_model->setPosition(ccp(180.f, 110.f));
        m_mainLayer->addChild(m_model);

        auto chatTitle = CCLabelBMFont::create(
            "MESSAGE TO CHATGPT",
            "goldFont.fnt"
        );
        chatTitle->setScale(0.4f);
        chatTitle->setPosition(ccp(180.f, 80.f));
        m_mainLayer->addChild(chatTitle);

        m_message = CCTextInputNode::create(
            310.f, 30.f, "Enter your command", "bigFont.fnt"
        );
        m_message->setAllowedChars(ALLOWED_CHARS);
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
            "API NOT CONNECTED",
            "bigFont.fnt"
        );
        m_status->setScale(0.35f);
        m_status->setColor({255, 100, 100});
        m_status->setPosition(ccp(180.f, 250.f));
        m_mainLayer->addChild(m_status);

        return true;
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
        auto url = m_apiURL->getString();
        auto key = m_apiKey->getString();
        auto model = m_model->getString();
        auto message = m_message->getString();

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

        log::info("API URL: {}", url);
        log::info("Model: {}", model);
        log::info("Message: {}", message);

        FLAlertLayer::create(
            "CHATGPTController",
            "Special characters are now enabled.\n"
            "HTTP connection is not implemented yet.",
            "OK"
        )->show();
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
