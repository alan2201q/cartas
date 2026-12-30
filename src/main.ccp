#pragma once
#include "Data.hpp"
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>

constexpr float CW = 160.f, CH = 230.f;
constexpr float ANIM = .5f;

struct Art { Ref<CCTexture2D> texture; ccColor3B accent; bool light; };
inline std::map<int, Art>& artCache() { static auto* c = new std::map<int, Art>(); return *c; }

// CCDrawNode defaults to premultiplied blending, which turned translucent fills solid
inline CCDrawNode* drawNode() {
    auto node = CCDrawNode::create();
    node->setBlendFunc({GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA});
    return node;
}

inline CCDrawNode* roundRect(float w, float h, float r, ccColor4F fill, float border = 0.f, ccColor4F line = {0,0,0,0}) {
    std::vector<CCPoint> pts;
    r = std::min(r, std::min(w, h) / 2.f - 1.f);
    float cx[4] = {w/2-r, -w/2+r, -w/2+r, w/2-r};
    float cy[4] = {h/2-r, h/2-r, -h/2+r, -h/2+r};
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i <= 6; ++i) {
            float a = (c * 90.f + i * 15.f) * 3.14159265f / 180.f;
            pts.push_back({cx[c] + r * cosf(a), cy[c] + r * sinf(a)});
        }
    auto node = drawNode();
    node->drawPolygon(pts.data(), pts.size(), fill, border, line);
    return node;
}

inline ccColor4F rgba(ccColor3B c, float a) { return ccc4f(c.r/255.f, c.g/255.f, c.b/255.f, a); }

// Every level keeps the same GD font; overrides.json can force one
inline std::string fontFor(Level const& l) {
    auto custom = overrideValue(l, "font");
    if (!custom.empty()) return custom;
    constexpr int fonts[] = {3, 5, 8, 10, 11, 14, 15, 20, 23, 30};
    return fmt::format("gjFont{:02}.fnt", fonts[l.levelID % 10]);
}

// dark = black text with white outline, otherwise white text with black outline
inline CCNode* text(std::string const& s, std::string const& font, float height, float maxWidth, bool dark = false) {
    auto root = CCNode::create();
    auto make = [&](CCPoint offset, bool silhouette) {
        auto l = CCLabelBMFont::create(s.c_str(), font.c_str());
        if (!l) l = CCLabelBMFont::create(s.c_str(), "bigFont.fnt");
        auto size = l->getContentSize();
        float scale = height / std::max(size.height, 1.f);
        if (size.width * scale > maxWidth) scale = maxWidth / size.width;
        l->setScale(scale);
        l->setPosition(offset);
        if (silhouette) {
            if (auto shader = CCShaderCache::sharedShaderCache()->programForKey(kCCShader_PositionTextureA8Color)) {
                l->setShaderProgram(shader);
                l->setBlendFunc({GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA});
            }
        }
        root->addChild(l);
        return l;
    };
    if (dark) {
        for (int i = 0; i < 8; ++i)
            make({.8f * cosf(i * .785398f), .8f * sinf(i * .785398f)}, true);
        make({0, 0}, false)->setColor({0, 0, 0});
    } else {
        make({0, 0}, false);
    }
    return root;
}

class CardNode : public CCNode {
    CCNode *m_body = nullptr, *m_art = nullptr, *m_header = nullptr, *m_fx = nullptr, *m_info = nullptr;
    CCDrawNode* m_frame = nullptr;
    CCNode* m_shade = nullptr;
    async::TaskHolder<web::WebResponse> m_image;
    Level m_level;
    ccColor3B m_accent {120, 128, 150};
    bool m_light = false, m_hasArt = false, m_busy = false;
    int m_stage = 0;

    std::string nextURL() {
        auto base = fmt::format("https://levelthumbs.prevter.me/thumbnail/{}", m_level.levelID);
        // Small (640x360) is enough for a card and downloads much faster
        if (m_stage == 0) { ++m_stage; return base + "/small"; }
        if (m_stage == 1) { ++m_stage; return base; }
        auto yt = youtubeID(m_level.video);
        if (m_stage == 2 && !yt.empty()) {
            ++m_stage;
            return fmt::format("https://img.youtube.com/vi/{}/hqdefault.jpg", yt);
        }
        return "";
    }

    std::filesystem::path thumbPath() {
        auto dir = Mod::get()->getSaveDir() / "thumbs";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir / fmt::format("{}.img", m_level.levelID);
    }

    void load() {
        if (m_hasArt || m_busy) return;
        auto it = artCache().find(m_level.levelID);
        if (it != artCache().end()) return showArt(it->second);
        // Thumbnails are kept on disk so later openings are instant
        if (m_stage == 0) {
            auto saved = utils::file::readBinary(thumbPath());
            if (saved.isOk() && decode(saved.unwrap())) return;
        }
        auto url = nextURL();
        if (url.empty()) return;
        m_busy = true;
        m_image.spawn(web::WebRequest().timeout(std::chrono::seconds(15)).get(url), [this](web::WebResponse res) {
            m_busy = false;
            if (res.ok() && decode(res.data())) {
                (void)utils::file::writeBinary(thumbPath(), res.data());
                return;
            }
            Loader::get()->queueInMainThread([self = Ref(this)] { self->load(); });
        });
    }

    bool decode(ByteVector const& bytes) {
        if (bytes.size() < 12) return false;
        auto format = bytes[0] == 'R' ? CCImage::kFmtWebp : bytes[0] == 0x89 ? CCImage::kFmtPng : CCImage::kFmtJpg;
        auto image = new CCImage();
        bool ok = image->initWithImageData(const_cast<uint8_t*>(bytes.data()), bytes.size(), format);
        auto texture = new CCTexture2D();
        ok = ok && texture->initWithImage(image);
        if (ok) {
            auto px = image->getData();
            int step = image->hasAlpha() ? 4 : 3;
            long total = static_cast<long>(image->getWidth()) * image->getHeight();
            long r = 0, g = 0, b = 0, n = 0;
            for (long i = 0; i < total; i += 97) {
                r += px[i*step]; g += px[i*step+1]; b += px[i*step+2]; ++n;
            }
            n = std::max(n, 1L);
            float ar = float(r) / n, ag = float(g) / n, ab = float(b) / n;
            float lum = .3f * ar + .59f * ag + .11f * ab;
            float boost = 190.f / std::max({ar, ag, ab, 1.f});
            // Soften saturation so the accent never overpowers the art
            float gray = lum * boost;
            auto ch = [&](float v) { return static_cast<GLubyte>(std::clamp(v * boost * .7f + gray * .3f, 0.f, 230.f)); };
            Art art { texture, {ch(ar), ch(ag), ch(ab)}, lum > 125.f };
            if (artCache().size() > 30) artCache().clear();
            artCache()[m_level.levelID] = art;
            showArt(art);
        }
        texture->release();
        image->release();
        return ok;
    }

    void showArt(Art const& art) {
        m_hasArt = true;
        m_accent = art.accent;
        m_light = art.light;
        m_art->removeAllChildren();
        auto clip = CCClippingNode::create(roundRect(146, 104, 7, ccc4f(1,1,1,1)));
        auto spr = CCSprite::createWithTexture(art.texture);
        auto size = spr->getContentSize();
        spr->setScale(std::max(146 / size.width, 104 / size.height));
        clip->addChild(spr);
        clip->setPosition({0, 24});
        m_art->addChild(clip);
        style();
        drawInfo();
        if (onArt) onArt();
    }

    // Unique decoration per level
    void drawPattern() {
        auto node = drawNode();
        auto color = rgba(m_accent, .22f);
        int kind = m_level.levelID % 4;
        float gap = 14.f + m_level.levelID % 7;
        for (float x = -CW/2 + 10; x < CW/2 - 8; x += gap)
            for (float y = -CH/2 + 10; y < CH/2 - 8; y += gap) {
                if (kind == 0) node->drawSegment({x, y}, {x + 5, y + 5}, .7f, color);
                else if (kind == 1) node->drawDot({x, y}, 1.3f, color);
                else if (kind == 2) {
                    node->drawSegment({x - 3, y}, {x, y + 3}, .5f, color);
                    node->drawSegment({x, y + 3}, {x + 3, y}, .5f, color);
                } else {
                    node->drawSegment({x - 2, y}, {x + 2, y}, .5f, color);
                    node->drawSegment({x, y - 2}, {x, y + 2}, .5f, color);
                }
            }
        m_frame->addChild(node);
    }

    // Tiny four point star
    CCDrawNode* star(float size, ccColor4F color) {
        auto n = drawNode();
        n->drawSegment({-size, 0}, {size, 0}, .5f, color);
        n->drawSegment({0, -size}, {0, size}, .5f, color);
        n->drawDot({0, 0}, size * .35f, color);
        return n;
    }

    // Top 75: a generated combination per level. 76-150: a calmer version
    void decorate() {
        m_fx->removeAllChildren();
        if (m_level.position > 150) return;
        bool epic = m_level.position <= 75;
        int seed = m_level.levelID;
        auto main = rgba(m_accent, 1);
        ccColor3B alt { m_accent.b, m_accent.r, m_accent.g };
        auto second = epic ? rgba(alt, 1) : ccc4f(.85f, .88f, .95f, 1);
        auto art = drawNode();
        m_fx->addChild(art);
        for (int i = 1; i <= (epic ? 4 : 2); ++i)
            art->addChild(roundRect(CW + i*4, CH + i*4, 12 + i*2, ccc4f(0,0,0,0), 1.2f, rgba(m_accent, .34f / i)));
        for (int sx : {-1, 1}) for (int sy : {-1, 1}) {
            CCPoint c {sx * (CW/2 - 5), sy * (CH/2 - 5)};
            int kind = epic ? seed % 3 : 0;
            if (kind == 0) {
                art->drawSegment(c + ccp(-6, 0), c + ccp(0, 6), 1.2f, second);
                art->drawSegment(c + ccp(0, 6), c + ccp(6, 0), 1.2f, second);
                art->drawSegment(c + ccp(6, 0), c + ccp(0, -6), 1.2f, second);
                art->drawSegment(c + ccp(0, -6), c + ccp(-6, 0), 1.2f, second);
                art->drawDot(c, 2.2f, main);
            } else if (kind == 1) {
                for (int k = 0; k < 3; ++k)
                    art->drawSegment(c, c + ccp(sx * (12 - k*4), sy * (2 + k*5)), 1.3f - k * .2f, second);
            } else {
                art->drawSegment(c + ccp(sx*4, sy*4), c + ccp(-sx*14, sy*4), 1.6f, second);
                art->drawSegment(c + ccp(sx*4, sy*4), c + ccp(sx*4, -sy*14), 1.6f, second);
            }
        }
        if (!epic) return;
        int edge = (seed / 3) % 5;
        for (int sx : {-1, 1}) for (int i = -3; i <= 3; ++i) {
            CCPoint p {sx * CW/2, i * 24.f};
            if (edge == 0) art->drawSegment(p, p + ccp(sx * (9 - std::abs(i) * 2), 0), 1.4f, main);
            else if (edge == 1) art->drawDot(p, 2.4f, i % 2 ? main : second);
            else if (edge == 2) {
                art->drawSegment(p + ccp(0, 5), p + ccp(sx * 5, 0), 1, second);
                art->drawSegment(p + ccp(sx * 5, 0), p + ccp(0, -5), 1, second);
            } else if (edge == 3) art->drawSegment(p + ccp(0, -7), p + ccp(sx * 4, 7), 1, main);
            else if (i % 2 == 0) art->drawSegment(p + ccp(sx*3, -8), p + ccp(sx*3, 8), 1.5f, second);
        }
        int peaks = 3 + (seed / 7) % 4;
        for (int i = 0; i < peaks; ++i) {
            float x = (i - (peaks - 1) / 2.f) * 14;
            float h = 8 + (i == peaks / 2 ? 5 : 0);
            art->drawSegment({x - 6, CH/2}, {x, CH/2 + h}, 1.1f, second);
            art->drawSegment({x, CH/2 + h}, {x + 6, CH/2}, 1.1f, second);
            art->drawDot({x, CH/2 + h}, 1.8f, main);
        }
        int motion = (seed / 15) % 3;
        for (int i = 0; i < 8; ++i) {
            auto spark = star(2.5f + (seed + i) % 3, i % 2 ? main : second);
            float side = i % 2 ? 1.f : -1.f;
            CCPoint home {side * (CW/2 + 3), -CH/2 + 20 + (i * 67 + seed) % 190};
            spark->setPosition(home);
            float time = .7f + (i % 4) * .25f;
            CCActionInterval* go = motion == 0 ? static_cast<CCActionInterval*>(CCScaleTo::create(time, .15f))
                : motion == 1 ? static_cast<CCActionInterval*>(CCMoveBy::create(time, {0, 16}))
                : static_cast<CCActionInterval*>(CCMoveBy::create(time, {side * 9, 6}));
            CCActionInterval* back = motion == 0 ? static_cast<CCActionInterval*>(CCScaleTo::create(time, 1))
                : static_cast<CCActionInterval*>(CCMoveTo::create(time, home));
            spark->runAction(CCRepeatForever::create(CCSequence::create(go, back, nullptr)));
            m_fx->addChild(spark);
        }
    }

    // Acid fire that eats the card from the inside out
    CCDrawNode *m_hole = nullptr, *m_flame = nullptr;
    float m_burnTime = 0.f, m_reach = 0.f;
    CCPoint m_origin;
    std::function<void()> m_burnDone;

    void burnTick(float dt) {
        m_burnTime += dt;
        float t = std::min(m_burnTime / 1.3f, 1.f);
        m_hole->clear();
        m_flame->clear();
        constexpr int N = 44;
        CCPoint pts[N];
        for (int i = 0; i < N; ++i) {
            float a = i * 6.2831853f / N;
            float noise = .2f * sinf(i * 2.7f + m_level.levelID) + .12f * sinf(i * 5.3f + m_burnTime * 9);
            float r = t * t * m_reach * (1.f + noise) + t * 8;
            pts[i] = m_origin + ccp(cosf(a) * r, sinf(a) * r);
        }
        auto inside = [](CCPoint p) { return std::abs(p.x) < CW/2 && std::abs(p.y) < CH/2; };
        auto white = ccc4f(1,1,1,1);
        for (int i = 0; i < N; ++i) {
            CCPoint tri[3] = {m_origin, pts[i], pts[(i + 1) % N]};
            m_hole->drawPolygon(tri, 3, white, 0, white);
            if (inside(pts[i]) && inside(pts[(i + 1) % N])) {
                m_flame->drawSegment(pts[i], pts[(i + 1) % N], 5.f, rgba(m_accent, .35f));
                m_flame->drawSegment(pts[i], pts[(i + 1) % N], 2.f, rgba(m_accent, 1));
                m_flame->drawSegment(pts[i], pts[(i + 1) % N], .7f, ccc4f(1, 1, .9f, .9f));
            }
            if (inside(pts[i])) {
                auto out = pts[i] - m_origin;
                float len = std::max(std::hypot(out.x, out.y), 1.f);
                auto dir = ccp(out.x / len, out.y / len);
                auto side = ccp(-dir.y, dir.x) * 4.f;
                float high = 7.f + 5.f * sinf(m_burnTime * 17 + i * 1.9f);
                CCPoint flame[3] = {pts[i] - side, pts[i] + dir * high + ccp(0, high), pts[i] + side};
                m_flame->drawPolygon(flame, 3, rgba(m_accent, .7f), 0, rgba(m_accent, .7f));
            }
            // embers and acid bubbles ahead of the front
            float life = std::fmod(m_burnTime * 1.6f + i * .137f, 1.f);
            CCPoint ember = m_origin + (pts[i] - m_origin) * (1.f + life * .25f) + ccp(0, life * 24);
            if (std::abs(ember.x) < CW && std::abs(ember.y) < CH)
                m_flame->drawDot(ember, 2.6f * (1 - life), rgba(m_accent, 1 - life));
            if (i % 4 == 0) m_hole->drawDot(m_origin + (pts[i] - m_origin) * 1.18f, 9.f * t * (1 - t) * 2, white);
        }
        if (t >= 1.f) {
            this->unschedule(schedule_selector(CardNode::burnTick));
            m_flame->clear();
            if (m_burnDone) m_burnDone();
        }
    }

    void style() {
        m_frame->removeAllChildren();
        decorate();
        drawPattern();
        m_frame->addChild(roundRect(CW, CH, 12, ccc4f(0,0,0,0), 1.6f, rgba(m_accent, 1)));
        m_frame->addChild(roundRect(CW - 8, CH - 8, 9, ccc4f(0,0,0,0), .4f, ccc4f(1,1,1,.3f)));
        m_header->removeAllChildren();
        auto plate = roundRect(146, 32, 7, plateColor());
        plate->setPosition({0, 94});
        m_header->addChild(plate);
        auto name = text(m_level.name, fontFor(m_level), 18, 138, m_light);
        name->setPosition({0, 100});
        m_header->addChild(name);
        auto rank = text(fmt::format("AREDL #{}", m_level.position), "bigFont.fnt", 8, 120, m_light);
        rank->setPosition({0, 85});
        m_header->addChild(rank);
    }

    ccColor4F plateColor() {
        return m_light ? ccc4f(.92f, .93f, .95f, .94f) : ccc4f(.02f, .025f, .04f, .82f);
    }

    void drawInfo() {
        m_info->removeAllChildren();
        if (!m_level.detailed) {
            auto wait = text(tr(Txt::Loading), "bigFont.fnt", 10, 120);
            wait->setPosition({0, -60});
            m_info->addChild(wait);
            return;
        }
        auto plate = roundRect(146, 38, 8, plateColor(), .6f, rgba(m_accent, .9f));
        plate->setPosition({0, -53});
        m_info->addChild(plate);
        float y = -45;
        auto row = [&](Txt key, std::string const& value, float height) {
            auto l = text(fmt::format("{}: {}", tr(key), value), "bigFont.fnt", height, 136, m_light);
            l->setPosition({0, y});
            y -= 17;
            m_info->addChild(l);
        };
        row(Txt::Creator, creditName(m_level), 11);
        row(Txt::Verifier, m_level.verifier.empty() ? tr(Txt::NA) : m_level.verifier, 10);

        bool on = m_level.video.starts_with("https://");
        auto glow = roundRect(112, 30, 15, rgba(m_accent, on ? .35f : .1f), 1.4f, rgba(m_accent, on ? 1.f : .3f));
        glow->setPosition({0, -91});
        m_info->addChild(glow);
        auto shine = roundRect(100, 9, 4, ccc4f(1, 1, 1, on ? .16f : .05f));
        shine->setPosition({0, -84});
        m_info->addChild(shine);
        auto label = text(tr(Txt::Video), fontFor(m_level), 14, 98);
        label->setPosition({0, -91});
        m_info->addChild(label);
    }

    bool init(Level const& level) {
        if (!CCNode::init()) return false;
        m_level = level;
        m_body = CCNode::create();
        this->addChild(m_body);
        auto shadow = roundRect(CW + 6, CH + 6, 14, ccc4f(0,0,0,.45f));
        shadow->setPosition({4, -5});
        m_body->addChild(shadow, -1);
        m_body->addChild(roundRect(CW, CH, 12, ccc4f(.05f,.06f,.09f,1)), 0);
        m_frame = drawNode();
        m_body->addChild(m_frame, 1);
        m_art = CCNode::create();
        m_body->addChild(m_art, 2);
        m_fx = CCNode::create();
        m_body->addChild(m_fx, 3);
        m_header = CCNode::create();
        m_body->addChild(m_header, 4);
        m_info = CCNode::create();
        m_body->addChild(m_info, 4);
        m_shade = CCNode::create();
        m_body->addChild(m_shade, 5);
        style();
        load();
        return true;
    }

public:
    std::function<void()> onArt;

    void burn(CCPoint origin, std::function<void()> done) {
        m_origin = origin;
        // enough radius to reach the farthest corner, decorations included
        m_reach = std::hypot(std::abs(origin.x) + CW/2 + 18, std::abs(origin.y) + CH/2 + 18) * 1.5f;
        m_burnDone = std::move(done);
        this->stopAllActions();
        m_body->stopAllActions();
        m_hole = drawNode();
        auto clip = CCClippingNode::create(m_hole);
        clip->setInverted(true);
        m_body->retain();
        m_body->removeFromParentAndCleanup(false);
        clip->addChild(m_body);
        m_body->release();
        this->addChild(clip);
        m_flame = drawNode();
        this->addChild(m_flame, 1);
        this->schedule(schedule_selector(CardNode::burnTick));
    }

    static CardNode* create(Level const& level) {
        auto ret = new CardNode();
        if (ret->init(level)) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }

    void refresh(Level const& level) {
        m_level = level;
        drawInfo();
        load();
    }

    // depth 0 is the selected card
    void place(CCPoint center, int depth, bool animate) {
        CCPoint pos = center + ccp(depth * 24.f, depth * 5.f);
        float scale = 1.f - depth * .065f, rot = depth * 2.2f;
        this->stopAllActions();
        m_body->stopAllActions();
        if (animate) {
            this->runAction(CCEaseSineInOut::create(CCMoveTo::create(ANIM, pos)));
            this->runAction(CCEaseSineInOut::create(CCScaleTo::create(ANIM, scale)));
            this->runAction(CCEaseSineInOut::create(CCRotateTo::create(ANIM, rot)));
        } else {
            this->setPosition(pos);
            this->setScale(scale);
            this->setRotation(rot);
        }
        m_shade->removeAllChildren();
        if (depth) m_shade->addChild(roundRect(CW, CH, 12, ccc4f(0, 0, 0, depth * .17f)));
        if (depth == 0) {
            auto up = CCEaseSineInOut::create(CCMoveTo::create(1.6f, {0, 3}));
            auto down = CCEaseSineInOut::create(CCMoveTo::create(1.6f, {0, 0}));
            m_body->runAction(CCRepeatForever::create(CCSequence::create(up, down, nullptr)));
        }
    }

    void leave() {
        m_image.cancel();
        onArt = nullptr;
        this->stopAllActions();
        this->runAction(CCEaseSineInOut::create(CCMoveBy::create(.4f, {-70, -10})));
        this->runAction(CCSequence::create(
            CCEaseSineInOut::create(CCScaleTo::create(.4f, .01f)),
            CCRemoveSelf::create(), nullptr));
    }
};
