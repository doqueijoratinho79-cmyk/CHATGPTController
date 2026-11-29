#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>

using namespace geode::prelude;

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

        log::info("CHATGPTController: botao criado!");

        return true;
    }

    void onChatGPT(CCObject*) {
        FLAlertLayer::create(
            "CHATGPTController",
            "O controlador esta ativo!\n\n"
            "Proxima etapa: interface da API OpenAI.",
            "OK"
        )->show();
    }
};
