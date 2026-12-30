#pragma once
#include "Card.hpp"
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <set>

// What the collection needs to come back the way it was left
struct CardsReturn { std::string query; int cardID = 0, levelID = 0; bool restore = false; };
inline CardsReturn& cardsReturn() { static CardsReturn state; return state; }

// Cross-fading player on its own FMOD channels
struct MusicFader {
    struct Track { FMOD::Sound* sound; FMOD::Channel* channel; float gain; bool out; };
    std::vector<Track> tracks;
    std::string current;

    void play(std::string const& path, float offset = 0.f) {
        if (path == current) return;
        for (auto& t : tracks) t.out = true;
        current = path;
        if (path.empty()) return;
        auto system = FMODAudioEngine::sharedEngine()->m_system;
        FMOD::Sound* sound = nullptr;
        if (system->createSound(path.c_str(), FMOD_LOOP_NORMAL | FMOD_CREATESTREAM, nullptr, &sound) != FMOD_OK) return;
        FMOD::Channel* channel = nullptr;
        if (system->playSound(sound, nullptr, true, &channel) != FMOD_OK) { sound->release(); return; }
        channel->setVolume(0.f);
        unsigned int length = 0, start = static_cast<unsigned int>(std::max(offset, 0.f) * 1000);
        sound->getLength(&length, FMOD_TIMEUNIT_MS);
        if (start > 0 && start + 1000 < length) {
            sound->setLoopPoints(start, FMOD_TIMEUNIT_MS, length - 1, FMOD_TIMEUNIT_MS);
            channel->setPosition(start, FMOD_TIMEUNIT_MS);
        }
        channel->setPaused(false);
        tracks.push_back({sound, channel, 0.f, false});
    }
    void tick(float dt, float volume) {
        for (auto it = tracks.begin(); it != tracks.end();) {
            it->gain = std::clamp(it->gain + (it->out ? -dt : dt) / 1.2f, 0.f, 1.f);
            it->channel->setVolume(it->gain * volume);
            if (it->out && it->gain <= 0.f) {
                it->channel->stop();
                it->sound->release();
                it = tracks.erase(it);
            } else ++it;
        }
    }
    void stop() {
        for (auto& t : tracks) { t.channel->stop(); t.sound->release(); }
        tracks.clear();
        current.clear();
    }
};

class CollectionPopup : public geode::Popup, public LevelManagerDelegate {
    std::vector<Level> m_levels;
    std::vector<int> m_filtered;
    std::map<int, Ref<CardNode>> m_cards;
    int m_index = 0;
    CCNode* m_stage = nullptr;
    CCLabelBMFont* m_status = nullptr;
    CCNode* m_back = nullptr;
    int m_keepID = 0;
    CCPoint m_burnFrom {230, 160};
    int m_shownArt = 0;
    MusicFader m_music;
    std::map<int, Ref<GJGameLevel>> m_gdLevels;
    std::set<std::string> m_refreshed;
    std::set<int> m_songRequests;
    int m_songFor = 0, m_pendingSong = 0, m_openWhenReady = 0, m_bgOrder = 0;
    CCNode* m_songFace = nullptr;
    CCMenuItemSpriteExtra* m_songButton = nullptr;
    async::TaskHolder<web::WebResponse> m_offsetTask;
    std::string m_songPath;
    std::chrono::steady_clock::time_point m_lastTap {}, m_downloadStart {};
    int m_taps = 0, m_songID = 0;
    bool m_burning = false, m_burnDone = false, m_downloading = false, m_songFailed = false;
    float m_poll = 0.f;
    bool m_wasPaused = false, m_dragging = false;
    CCPoint m_touchStart;
    std::string m_query;
    async::TaskHolder<web::WebResponse> m_list, m_detail, m_creators;

    static constexpr char const* API = "https://api.aredl.net/v2/api/aredl/levels";

    CCMenuItemSpriteExtra* button(CCNode*& face, CCPoint pos, SEL_MenuHandler cb) {
        face = CCNode::create();
        face->setContentSize({112, 30});
        auto item = CCMenuItemSpriteExtra::create(face, this, cb);
        item->setPosition(pos);
        m_buttonMenu->addChild(item);
        return item;
    }

    void paint(CCNode* face, CCMenuItemSpriteExtra* item, Txt key, bool on) {
        face->removeAllChildren();
        ccColor3B accent {110, 118, 140};
        std::string font = "bigFont.fnt";
        if (auto l = current()) {
            font = fontFor(*l);
            auto it = artCache().find(l->levelID);
            if (it != artCache().end()) accent = it->second.accent;
        }
        auto glow = roundRect(112, 30, 15, rgba(accent, on ? .35f : .1f), 1.4f, rgba(accent, on ? 1.f : .3f));
        glow->setPosition({56, 15});
        face->addChild(glow);
        auto shine = roundRect(100, 9, 4, ccc4f(1, 1, 1, on ? .16f : .05f));
        shine->setPosition({56, 22});
        face->addChild(shine);
        auto label = text(tr(key), font, 14, 98);
        label->setPosition({56, 15});
        face->addChild(label);
        item->setEnabled(on);
    }

    void dropOlderArt(CCNode* top) {
        std::vector<CCNode*> old;
        for (auto child : CCArrayExt<CCNode*>(m_back->getChildren()))
            if (child->getZOrder() < top->getZOrder()) old.push_back(child);
        for (auto child : old) child->removeFromParent();
    }

    // Full screen blurred art of the selected level, cross-fading with a slow zoom
    void updateTheme() {
        auto l = current();
        if (!l || l->levelID == m_shownArt) return;
        auto it = artCache().find(l->levelID);
        if (it == artCache().end()) return;
        m_shownArt = l->levelID;
        auto win = CCDirector::get()->getWinSize();
        auto spr = CCSprite::createWithTexture(it->second.texture);
        auto size = spr->getContentSize();
        float scale = std::max(win.width / size.width, win.height / size.height) * 1.02f;
        spr->setScale(scale);
        spr->setPosition(win / 2);
        spr->setOpacity(0);
        spr->runAction(CCSequence::create(CCFadeTo::create(.45f, 255),
            CCCallFuncN::create(this, callfuncN_selector(CollectionPopup::dropOlderArt)), nullptr));
        spr->runAction(CCRepeatForever::create(CCSequence::create(
            CCEaseSineInOut::create(CCScaleTo::create(6.f, scale * 1.14f)),
            CCEaseSineInOut::create(CCScaleTo::create(6.f, scale)), nullptr)));
        m_back->addChild(spr, ++m_bgOrder);
    }

    bool init() override {
        if (!Popup::init(460.f, 315.f)) return false;
        m_bgSprite->setVisible(false);
        this->setOpacity(235);
        m_back = CCNode::create();
        this->addChild(m_back, 0);
        auto dim = CCLayerColor::create({0, 0, 0, 115});
        this->addChild(dim, 0);
        this->reorderChild(m_mainLayer, 1);
        m_closeBtn->setPosition({18, 292});
        m_stage = CCNode::create();
        m_mainLayer->addChild(m_stage, 1);
        m_buttonMenu->setZOrder(10);

        auto input = TextInput::create(220.f, tr(Txt::Search));
        input->setPosition({230, 298});
        input->setScale(.8f);
        input->setCommonFilter(CommonFilter::Any);
        input->setCallback([this](std::string const& q) { m_query = q; filter(); });
        m_mainLayer->addChild(input, 11);

        for (int dir : {-1, 1}) {
            auto arrow = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            arrow->setFlipX(dir > 0);
            arrow->setScale(.8f);
            auto item = CCMenuItemSpriteExtra::create(arrow, this, menu_selector(CollectionPopup::onArrow));
            item->setTag(dir);
            item->setPosition({230.f + dir * 185.f, 160});
            m_buttonMenu->addChild(item);
        }

        auto gear = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
        gear->setScale(.5f);
        auto gearItem = CCMenuItemSpriteExtra::create(gear, this, menu_selector(CollectionPopup::onSettings));
        gearItem->setPosition({442, 292});
        m_buttonMenu->addChild(gearItem);
        m_songButton = button(m_songFace, {437, 38}, menu_selector(CollectionPopup::onSong));
        m_songButton->setVisible(false);
        FMODAudioEngine::sharedEngine()->m_backgroundMusicChannel->getPaused(&m_wasPaused);
        this->setKeyboardEnabled(true);
        this->schedule(schedule_selector(CollectionPopup::tick));

        m_status = CCLabelBMFont::create(tr(Txt::Loading).c_str(), "bigFont.fnt");
        m_status->setScale(.5f);
        m_status->setPosition({230, 160});
        m_mainLayer->addChild(m_status, 5);
        auto& back = cardsReturn();
        if (back.restore) {
            back.restore = false;
            m_query = back.query;
            m_keepID = back.cardID;
            input->setString(m_query, false);
        }
        fetchList();
        return true;
    }

    void fetchList() {
        auto cached = parseList(Mod::get()->getSavedValue<matjson::Value>("list-cache"));
        if (!cached.empty()) { m_levels = std::move(cached); applyDetails(); filter(); }
        m_list.spawn(web::WebRequest().timeout(std::chrono::seconds(30)).get(API), [this](web::WebResponse res) {
            auto json = res.json();
            std::vector<Level> fresh;
            if (res.ok() && json.isOk()) fresh = parseList(json.unwrap());
            if (fresh.empty()) {
                if (m_levels.empty()) m_status->setString(tr(Txt::Error).c_str());
                return;
            }
            Mod::get()->setSavedValue("list-cache", json.unwrap());
            m_keepID = current() ? current()->levelID : 0;
            clearCards();
            m_levels = std::move(fresh);
            m_refreshed.clear();
            applyDetails();
            filter();
        });
    }

    void applyDetails() {
        auto saved = Mod::get()->getSavedValue<matjson::Value>("details");
        for (auto& l : m_levels) {
            if (!saved.contains(l.uuid)) continue;
            auto const& v = saved[l.uuid];
            l.publisher = str(v, "p"); l.verifier = str(v, "v"); l.date = str(v, "d");
            l.video = str(v, "u"); l.firstCreator = str(v, "f");
            l.creatorCount = v["n"].asInt().unwrapOr(0);
            l.detailed = l.creditsLoaded = true;
        }
    }

    void saveDetails(Level const& l) {
        if (!l.detailed || !l.creditsLoaded) return;
        auto saved = Mod::get()->getSavedValue<matjson::Value>("details");
        if (!saved.isObject()) saved = matjson::Value::object();
        auto v = matjson::Value::object();
        v["p"] = l.publisher; v["v"] = l.verifier; v["d"] = l.date;
        v["u"] = l.video; v["f"] = l.firstCreator; v["n"] = l.creatorCount;
        saved[l.uuid] = v;
        Mod::get()->setSavedValue("details", saved);
    }

    void clearCards() {
        for (auto& [_, card] : m_cards) card->removeFromParent();
        m_cards.clear();
    }

    void filter() {
        if (m_burning) return;
        auto query = utils::string::toLower(m_query);
        m_filtered.clear();
        for (int i = 0; i < static_cast<int>(m_levels.size()); ++i)
            if (utils::string::toLower(m_levels[i].name).find(query) != std::string::npos)
                m_filtered.push_back(i);
        m_index = 0;
        for (int i = 0; i < static_cast<int>(m_filtered.size()); ++i)
            if (m_levels[m_filtered[i]].levelID == m_keepID) m_index = i;
        m_keepID = 0;
        layout(true);
    }

    Level* current() {
        return m_filtered.empty() ? nullptr : &m_levels[m_filtered[m_index]];
    }

    void layout(bool animate) {
        int count = std::min<int>(5, m_filtered.size());
        std::map<int, Ref<CardNode>> next;
        for (int depth = count - 1; depth >= 0; --depth) {
            int i = m_filtered[(m_index + depth) % m_filtered.size()];
            Ref<CardNode> card;
            bool fresh = !m_cards.contains(i);
            if (fresh) {
                card = CardNode::create(m_levels[i]);
                card->place({230, 160}, 4, false);
                m_stage->addChild(card);
            } else {
                card = m_cards[i];
                m_cards.erase(i);
            }
            card->refresh(m_levels[i]);
            m_stage->reorderChild(card, 10 - depth);
            card->onArt = [this] { updateTheme(); };
            card->place({230, 160}, depth, animate);
            next[i] = card;
        }
        for (auto& [_, card] : m_cards) card->leave();
        m_cards = std::move(next);
        m_status->setString(m_filtered.empty() && !m_levels.empty() ? tr(Txt::NoResults).c_str()
            : m_levels.empty() ? tr(Txt::Loading).c_str() : "");
        updateTheme();
        // Debounce so fast browsing does not hit the AREDL rate limit
        this->stopActionByTag(77);
        auto wait = CCSequence::create(CCDelayTime::create(.3f),
            CCCallFunc::create(this, callfunc_selector(CollectionPopup::fetchDetail)), nullptr);
        wait->setTag(77);
        this->runAction(wait);
    }

    void redraw(int i) {
        if (m_cards.contains(i)) m_cards[i]->refresh(m_levels[i]);
    }

    void fetchDetail() {
        if (!current()) return;
        int i = m_filtered[m_index];
        auto uuid = m_levels[i].uuid;
        // uuid check: the list may be replaced while a request is in flight
        auto valid = [this, i, uuid] { return i < static_cast<int>(m_levels.size()) && m_levels[i].uuid == uuid; };
        requestSong();
        bool stale = !m_refreshed.contains(uuid);
        m_refreshed.insert(uuid);
        if (stale || !m_levels[i].detailed) {
            m_detail.spawn(web::WebRequest().get(fmt::format("{}/{}", API, uuid)), [this, i, valid](web::WebResponse res) {
                auto json = res.json();
                if (!res.ok() || !json.isOk() || !valid()) return;
                parseDetail(m_levels[i], json.unwrap());
                saveDetails(m_levels[i]);
                redraw(i);
            });
        }
        if (stale || !m_levels[i].creditsLoaded) {
            m_creators.spawn(web::WebRequest().get(fmt::format("{}/{}/creators", API, uuid)), [this, i, valid](web::WebResponse res) {
                auto json = res.json();
                if (!res.ok() || !json.isOk() || !valid()) return;
                parseCreators(m_levels[i], json.unwrap());
                saveDetails(m_levels[i]);
                redraw(i);
            });
        }
    }

    // Exact link if set in overrides.json, otherwise a YouTube search for the showcase
    static std::string showcaseURL(Level const& l) {
        auto url = overrideValue(l, "showcase");
        if (url.starts_with("https://")) return url;
        url = "https://www.youtube.com/results?search_query=";
        for (unsigned char c : l.name + " geometry dash showcase")
            url += std::isalnum(c) ? std::string(1, c) : fmt::format("%{:02X}", c);
        return url;
    }

    void step(int dir) {
        int n = m_filtered.size();
        if (n == 0 || m_burning) return;
        m_openWhenReady = 0;
        m_index = (m_index + dir + n) % n;
        layout(true);
    }
    void onArrow(CCObject* sender) { step(sender->getTag()); }
    void onSettings(CCObject*) { openSettingsPopup(Mod::get()); }

    void requestSong() {
        auto l = current();
        if (!l) return;
        m_songFor = l->levelID;
        m_pendingSong = 0;
        m_downloading = m_songFailed = false;
        m_offsetTask.cancel();
        paintSong(false);
        if (m_gdLevels.contains(m_songFor)) return startSong();
        m_music.play("");
        auto glm = GameLevelManager::sharedState();
        glm->m_levelManagerDelegate = this;
        glm->getOnlineLevels(GJSearchObject::create(SearchType::Search, std::to_string(m_songFor)));
    }

    void loadLevelsFinished(CCArray* levels, char const*) override {
        if (!levels) return;
        for (auto level : CCArrayExt<GJGameLevel*>(levels))
            m_gdLevels[level->m_levelID.value()] = level;
        if (m_gdLevels.contains(m_songFor)) startSong();
        if (m_burnDone && m_openWhenReady && m_gdLevels.contains(m_openWhenReady)) queueOpen(m_openWhenReady);
    }
    void loadLevelsFailed(char const*) override {
        if (m_burning) restoreCard();
    }

    void startSong() {
        auto level = m_gdLevels[m_songFor];
        m_songID = level->m_songID;
        if (m_songID == 0) {
            std::string file = LevelTools::getAudioFileName(level->m_audioTrack);
            m_songPath = CCFileUtils::sharedFileUtils()->fullPathForFilename(file.c_str(), false);
            return playWithOffset();
        }
        m_pendingSong = m_songID;
        checkSong();
    }

    // pathForSong is what Jukebox hooks, so an active NONG is played automatically
    void checkSong() {
        if (!m_pendingSong) return;
        auto manager = MusicDownloadManager::sharedState();
        std::string path = manager->pathForSong(m_pendingSong);
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            m_pendingSong = 0;
            m_downloading = false;
            m_songPath = path;
            paintSong(false);
            return playWithOffset();
        }
        m_music.play("");
        if (m_downloading) {
            if (manager->getSongInfoObject(m_pendingSong) && m_songRequests.insert(m_pendingSong).second)
                manager->downloadSong(m_pendingSong);
            if (std::chrono::steady_clock::now() - m_downloadStart > std::chrono::seconds(30)) {
                m_downloading = false;
                m_songFailed = true;
            }
        }
        paintSong(true);
    }

    void paintSong(bool show) {
        m_songButton->setVisible(show);
        if (show) paint(m_songFace, m_songButton,
            m_songFailed ? Txt::OpenLevel : m_downloading ? Txt::Getting : Txt::GetSong, !m_downloading);
        else m_songButton->setEnabled(false);
    }

    void onSong(CCObject*) {
        if (m_burning || !m_pendingSong) return;
        if (m_songFailed) {
            // The level page has the song widget, where Jukebox lets you add a NONG
            if (!Loader::get()->isModLoaded("fleym.nongd"))
                web::openLinkInBrowser("https://geode-sdk.org/mods/fleym.nongd");
            else { m_burnFrom = {230, 160}; ignite(); }
            return;
        }
        m_downloading = true;
        m_downloadStart = std::chrono::steady_clock::now();
        m_songRequests.erase(m_pendingSong);
        auto manager = MusicDownloadManager::sharedState();
        if (!manager->getSongInfoObject(m_pendingSong)) manager->getSongInfo(m_pendingSong, true);
        checkSong();
    }

    // kA13 in the level settings is the song start offset in seconds
    static float parseOffset(std::string const& response) {
        auto parts = utils::string::split(response, ":");
        for (size_t i = 0; i + 1 < parts.size(); i += 2) {
            if (parts[i] != "4") continue;
            std::string data = ZipUtils::decompressString(parts[i + 1], false, 11);
            auto header = utils::string::split(data.substr(0, data.find(';')), ",");
            for (size_t k = 0; k + 1 < header.size(); k += 2)
                if (header[k] == "kA13") return utils::numFromString<float>(header[k + 1]).unwrapOr(0.f);
            return 0.f;
        }
        return -1.f;
    }

    void playWithOffset() {
        int id = m_songFor;
        auto key = std::to_string(id);
        auto saved = Mod::get()->getSavedValue<matjson::Value>("offsets");
        if (saved.contains(key))
            return m_music.play(m_songPath, static_cast<float>(saved[key].asDouble().unwrapOr(0)));
        m_music.play("");
        auto request = web::WebRequest();
        request.userAgent("");
        request.timeout(std::chrono::seconds(20));
        request.header("Content-Type", "application/x-www-form-urlencoded");
        request.bodyString(fmt::format("levelID={}&secret=Wmfd2893gb7", id));
        m_offsetTask.spawn(request.post("https://www.boomlings.com/database/downloadGJLevel22.php"),
            [this, id, key](web::WebResponse res) {
                float offset = res.ok() ? parseOffset(res.string().unwrapOr("")) : -1.f;
                if (offset >= 0.f) {
                    auto all = Mod::get()->getSavedValue<matjson::Value>("offsets");
                    if (!all.isObject()) all = matjson::Value::object();
                    all[key] = static_cast<double>(offset);
                    Mod::get()->setSavedValue("offsets", all);
                }
                if (m_songFor == id) m_music.play(m_songPath, std::max(offset, 0.f));
            });
    }

    // Triple tap: burn the card, then open the level
    void ignite() {
        auto card = topCard();
        if (!card || m_burning) return;
        if (PlayLayer::get() || LevelEditorLayer::get())
            return Notification::create(tr(Txt::NotHere))->show();
        int id = current()->levelID;
        m_burning = true;
        m_burnDone = false;
        m_openWhenReady = id;
        if (!m_gdLevels.contains(id)) requestLevel(id);
        card->burn(card->convertToNodeSpace(m_mainLayer->convertToWorldSpace(m_burnFrom)), [this, id] {
            m_burnDone = true;
            if (m_gdLevels.contains(id)) queueOpen(id);
        });
    }

    void requestLevel(int id) {
        auto glm = GameLevelManager::sharedState();
        glm->m_levelManagerDelegate = this;
        glm->getOnlineLevels(GJSearchObject::create(SearchType::Search, std::to_string(id)));
    }

    void restoreCard() {
        m_burning = false;
        m_openWhenReady = 0;
        clearCards();
        layout(false);
    }

    void tick(float dt) {
        auto engine = FMODAudioEngine::sharedEngine();
        float volume = Mod::get()->getSettingValue<int64_t>("music-volume") / 100.f;
        engine->m_backgroundMusicChannel->setPaused(volume > 0.f ? true : m_wasPaused);
        m_music.tick(dt, volume);
        m_poll += dt;
        if (m_poll > .5f) { m_poll = 0.f; checkSong(); }
    }

    void onExit() override {
        m_music.stop();
        FMODAudioEngine::sharedEngine()->m_backgroundMusicChannel->setPaused(m_wasPaused);
        auto glm = GameLevelManager::sharedState();
        if (glm->m_levelManagerDelegate == this) glm->m_levelManagerDelegate = nullptr;
        Popup::onExit();
    }

    void queueOpen(int levelID) {
        m_openWhenReady = 0;
        Loader::get()->queueInMainThread([self = Ref(this), levelID] {
            if (!self->getParent() || !self->m_gdLevels.contains(levelID)) return;
            Ref<GJGameLevel> level = self->m_gdLevels[levelID];
            if (auto saved = GameLevelManager::sharedState()->getSavedLevel(levelID)) level = saved;
            auto& back = cardsReturn();
            back.query = self->m_query;
            back.cardID = back.levelID = levelID;
            self->onClose(nullptr);
            CCDirector::get()->replaceScene(CCTransitionFade::create(.5f, LevelInfoLayer::scene(level, false)));
        });
    }

    CardNode* topCard() {
        if (m_filtered.empty()) return nullptr;
        auto it = m_cards.find(m_filtered[m_index]);
        return it == m_cards.end() ? nullptr : it->second.data();
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        m_touchStart = m_mainLayer->convertToNodeSpace(touch->getLocation());
        m_dragging = !m_burning && topCard() && CCRect(150, 45, 160, 230).containsPoint(m_touchStart);
        if (m_dragging) topCard()->stopAllActions();
        return true;
    }
    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        if (!m_dragging || !topCard()) return;
        auto delta = m_mainLayer->convertToNodeSpace(touch->getLocation()) - m_touchStart;
        topCard()->setPosition(ccp(230, 160) + delta);
        topCard()->setRotation(delta.x * .05f);
    }
    void ccTouchEnded(CCTouch* touch, CCEvent*) override {
        if (!m_dragging || !topCard()) return;
        m_dragging = false;
        auto delta = m_mainLayer->convertToNodeSpace(touch->getLocation()) - m_touchStart;
        if (std::abs(delta.x) > 50) return step(delta.x < 0 ? 1 : -1);
        topCard()->place({230, 160}, 0, true);
        if (std::abs(delta.x) < 10 && std::abs(delta.y) < 10) {
            // Verification button printed on the card
            if (CCRect(174, 54, 112, 30).containsPoint(m_touchStart)) {
                m_taps = 0;
                if (current()->video.starts_with("https://")) onVideo();
                return;
            }
            // The picture opens the showcase
            if (CCRect(157, 132, 146, 104).containsPoint(m_touchStart)) {
                m_taps = 0;
                return onShowcase();
            }
            auto now = std::chrono::steady_clock::now();
            m_taps = now - m_lastTap < std::chrono::milliseconds(600) ? m_taps + 1 : 1;
            m_lastTap = now;
            if (m_taps >= 3) { m_taps = 0; m_burnFrom = m_touchStart; ignite(); }
        }
    }
    void ccTouchCancelled(CCTouch*, CCEvent*) override {
        m_dragging = false;
        if (topCard()) topCard()->place({230, 160}, 0, true);
    }

    void keyDown(enumKeyCodes key, double timestamp) override {
        if (key == KEY_Left) return step(-1);
        if (key == KEY_Right) return step(1);
        Popup::keyDown(key, timestamp);
    }
    void onVideo() {
        if (auto l = current()) web::openLinkInBrowser(l->video);
    }
    void onShowcase() {
        if (auto l = current()) web::openLinkInBrowser(showcaseURL(*l));
    }

public:
    static void reopen(CCScene* scene) {
        cardsReturn().restore = true;
        if (auto popup = create()) {
            popup->m_scene = scene;
            popup->show();
        }
    }

    static CollectionPopup* create() {
        auto ret = new CollectionPopup();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};
