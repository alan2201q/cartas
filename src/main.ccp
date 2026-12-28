#include <Geode/Geode.hpp>
#include <algorithm>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/cocos.hpp>

using namespace geode::prelude;

namespace {
    std::string tr(char const* en, char const* es, char const* ru) {
        auto lang = Mod::get()->getSettingValue<std::string>("language");
        if (lang == "Español") return es;
        if (lang == "Русский") return ru;
        return en;
    }

    class CardsPopup : public geode::Popup<> {
    protected:
        CCLabelBMFont* m_status = nullptr;
        CCLabelBMFont* m_cardTitle = nullptr;
        CCLabelBMFont* m_cardInfo = nullptr;
        CCMenu* m_actions = nullptr;
        std::vector<matjson::Value> m_levels;
        size_t m_index = 0;
        // Collection preview mode: every AREDL entry is available immediately.
        // No GD completion check or save-data modification is required.
        static constexpr bool ALL_CARDS_UNLOCKED = true;
        TaskHolder<web::WebResponse> m_request;

        bool setup() override {
            this->setTitle("EXTREME CARDS");
            auto win = CCDirector::sharedDirector()->getWinSize();
            m_status = CCLabelBMFont::create(tr("Connecting to AREDL...", "Conectando con AREDL...", "Подключение к AREDL..." ).c_str(), "bigFont.fnt");
            m_status->setScale(.38f);
            m_status->setPosition({m_size.width / 2, m_size.height - 48.f});
            m_mainLayer->addChild(m_status);

            auto frame = CCLayerColor::create({17, 18, 24, 255}, m_size.width - 54.f, m_size.height - 150.f);
            frame->setPosition({27.f, 82.f});
            m_mainLayer->addChild(frame);

            m_cardTitle = CCLabelBMFont::create("Loading...", "goldFont.fnt");
            m_cardTitle->setScale(.65f);
            m_cardTitle->setPosition({m_size.width / 2, m_size.height - 100.f});
            m_mainLayer->addChild(m_cardTitle);

            auto imagePanel = CCLayerColor::create({42, 43, 52, 255}, m_size.width - 92.f, 112.f);
            imagePanel->setPosition({46.f, m_size.height / 2 - 3.f});
            m_mainLayer->addChild(imagePanel);
            auto imageText = CCLabelBMFont::create(tr("LEVEL THUMBNAIL", "MINIATURA DEL NIVEL", "МИНИАТЮРА УРОВНЯ" ).c_str(), "goldFont.fnt");
            imageText->setScale(.42f);
            imageText->setPosition({imagePanel->getContentSize().width / 2, 56.f});
            imagePanel->addChild(imageText);

            m_cardInfo = CCLabelBMFont::create("", "chatFont.fnt");
            m_cardInfo->setAnchorPoint({0.f, 1.f});
            m_cardInfo->setScale(.48f);
            m_cardInfo->setPosition({50.f, m_size.height / 2 - 72.f});
            m_mainLayer->addChild(m_cardInfo);

            m_actions = CCMenu::create();
            m_actions->setPosition({0, 0});
            m_mainLayer->addChild(m_actions);
            auto prev = CCMenuItemSpriteExtra::create(CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png"), this, menu_selector(CardsPopup::previous));
            auto next = CCMenuItemSpriteExtra::create(CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png"), this, menu_selector(CardsPopup::next));
            if (prev) { prev->setPosition({42.f, m_size.height / 2 - 3.f}); m_actions->addChild(prev); }
            if (next) { next->setPosition({m_size.width - 42.f, m_size.height / 2 - 3.f}); next->setRotation(180.f); m_actions->addChild(next); }
            fetchLevels();
            return true;
        }

        void fetchLevels() {
            auto req = web::WebRequest();
            m_request.spawn(req.get("https://api.aredl.net/v2/api/aredl/levels"), [this](web::WebResponse response) {
                if (!response.ok()) {
                    setStatus(tr("AREDL unavailable. Try again later.", "AREDL no está disponible. Inténtalo más tarde.", "AREDL недоступен. Попробуйте позже."));
                    return;
                }
                auto parsed = matjson::parse(response.string().unwrapOr(""));
                if (!parsed) {
                    setStatus(tr("Could not read AREDL data.", "No se pudieron leer los datos de AREDL.", "Не удалось прочитать данные AREDL."));
                    return;
                }
                auto root = parsed.unwrap();
                if (!root.isArray()) {
                    setStatus(tr("Unexpected AREDL response.", "Respuesta inesperada de AREDL.", "Неожиданный ответ AREDL."));
                    return;
                }
                // AREDL is specifically the All Rated Extreme Demon List, so its
                // /levels collection is already the intended Extreme-only source.
                // Do not add Insane Demons from unrelated lists.
                for (auto const& level : root.asArray()) m_levels.push_back(level);
                std::stable_sort(m_levels.begin(), m_levels.end(), [](auto const& a, auto const& b) {
                    auto ar = a.get("position"); auto br = b.get("position");
                    return ar && br ? ar->asInt().unwrapOr(999999) < br->asInt().unwrapOr(999999) : false;
                });
                setStatus(fmt::format("{} {}", m_levels.size(), tr("Extreme Demon cards", "cartas Extreme Demon", "карточек Extreme Demon")));
                showCard();
            });
        }

        void setStatus(std::string const& value) {
            if (m_status) m_status->setString(value.c_str());
        }
        void showCard() {
            if (m_levels.empty()) return;
            auto const& level = m_levels[m_index];
            auto name = level.get("name");
            auto creator = level.get("publisher");
            auto pos = level.get("position");
            auto levelName = name ? name->asString().unwrapOr("Unknown") : "Unknown";
            auto creatorName = creator ? creator->asString().unwrapOr("Creator details load separately") : "Creator details load separately";
            auto position = pos ? pos->asInt().unwrapOr(0) : 0;
            m_cardTitle->setString(levelName.c_str());
            m_cardInfo->setString(fmt::format("AREDL #{}  |  {}\n{}: {}\n{}\n{}", position,
                tr("UNLOCKED", "DESBLOQUEADA", "ОТКРЫТА"),
                tr("Creator", "Creador", "Создатель"), creatorName,
                tr("Verifier: details are available from the level endpoint", "Verificador: consultar detalles del nivel", "Верификатор: данные уровня"),
                tr("Attempts / verified date: not supplied by the list endpoint", "Intentos / fecha: no disponibles en la lista", "Попытки / дата: нет в списке")).c_str());
        }
        void previous(CCObject*) { if (!m_levels.empty()) { m_index = (m_index + m_levels.size() - 1) % m_levels.size(); showCard(); } }
        void next(CCObject*) { if (!m_levels.empty()) { m_index = (m_index + 1) % m_levels.size(); showCard(); } }
    public:
        static CardsPopup* create() {
            auto ret = new CardsPopup();
            if (ret->init(340.f, 270.f, "GJ_square01.png")) { ret->autorelease(); return ret; }
            delete ret; return nullptr;
        }
    };

}

class $modify(ExtremeCardsMenuLayer, MenuLayer) {
    void onExtremeCards(CCObject*) {
        if (auto popup = CardsPopup::create()) popup->show();
    }

    bool init() {
        if (!MenuLayer::init()) return false;
        auto win = CCDirector::sharedDirector()->getWinSize();
        auto sprite = CCSprite::createWithSpriteFrameName("GJ_demonIcon_001.png");
        if (!sprite) sprite = CCSprite::createWithSpriteFrameName("GJ_demonIcon_2_001.png");
        if (!sprite) return true;
        sprite->setScale(.55f);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(ExtremeCardsMenuLayer::onExtremeCards));
        button->setID("extremecards-open-button");
        auto menu = CCMenu::create();
        menu->setID("extremecards-hud-menu");
        menu->setPosition({0.f, 0.f});
        button->setPosition({win.width - 34.f, 34.f});
        menu->addChild(button);
        this->addChild(menu, 100);
        return true;
    }
};
