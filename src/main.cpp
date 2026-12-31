#include "CollectionPopup.hpp"
#include <Geode/modify/LevelSearchLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>

static CCMenu* demonMenu(CCObject* target, SEL_MenuHandler callback) {
    auto icon = CCSprite::createWithSpriteFrameName("diffIcon_10_btn_001.png");
    icon->setScale(.9f);
    auto button = CCMenuItemSpriteExtra::create(icon, target, callback);
    auto caption = CCLabelBMFont::create(tr(Txt::Collection).c_str(), "bigFont.fnt");
    caption->setScale(.3f);
    caption->setPosition({button->getContentSize().width / 2, -3});
    button->addChild(caption);
    auto menu = CCMenu::createWithItem(button);
    auto win = CCDirector::get()->getWinSize();
    menu->setPosition({win.width - 32.f, 32.f});
    menu->setID("cards-menu"_spr);
    return menu;
}

struct $modify(CardsSearchLayer, LevelSearchLayer) {
    bool init(int type) {
        if (!LevelSearchLayer::init(type)) return false;
        cardsReturn().levelID = 0;
        this->addChild(demonMenu(this, menu_selector(CardsSearchLayer::onCards)), 10);
        return true;
    }
    void onCards(CCObject*) { CollectionPopup::create()->show(); }
};

struct $modify(CardsPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        this->addChild(demonMenu(this, menu_selector(CardsPauseLayer::onCards)), 10);
    }
    void onCards(CCObject*) { CollectionPopup::create()->show(); }
};

// The X goes back to the collection only for the level opened by burning a card
struct $modify(CardsInfoLayer, LevelInfoLayer) {
    struct Fields { bool fromCards = false; };

    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        m_fields->fromCards = level->m_levelID.value() == cardsReturn().levelID;
        return true;
    }
    void onBack(CCObject* sender) {
        if (!m_fields->fromCards) return LevelInfoLayer::onBack(sender);
        m_fields->fromCards = false;
        auto glm = GameLevelManager::sharedState();
        glm->m_levelDownloadDelegate = nullptr;
        glm->m_levelUpdateDelegate = nullptr;
        auto scene = LevelSearchLayer::scene(0);
        CollectionPopup::reopen(scene);
        CCDirector::get()->replaceScene(CCTransitionFade::create(.5f, scene));
    }
};
