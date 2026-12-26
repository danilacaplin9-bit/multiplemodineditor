#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

class DrawOverlay : public CCLayer {
    LevelEditorLayer* m_editor = nullptr;
    std::vector<CCNode*> m_tools;
    std::vector<std::vector<Ref<GameObject>>> m_strokes;
    CCDrawNode* m_preview = nullptr;
    CCPoint m_start, m_last;
    int m_mode = 0; // 0 = brush, 1 = line, 2 = curve
    CCPoint m_points[3]; // curve: start, middle handle, end
    int m_count = 0;     // how many ends are placed
    int m_grab = -1;     // point under the finger
    bool m_drawing = false;
    float m_width = 3.f;

    CCPoint toLevel(CCPoint p) { return m_editor->m_objectLayer->convertToNodeSpace(p); }

    // One stretched and rotated square per segment
    void segment(CCPoint from, CCPoint to) {
        auto a = toLevel(from), b = toLevel(to);
        float dx = b.x - a.x, dy = b.y - a.y;
        float length = std::sqrt(dx * dx + dy * dy);
        if (length < 1.f) return;
        auto data = fmt::format("1,{},2,{},3,{},6,{},128,{},129,{},21,1011,41,1,43,{}a{}a{}a1a1;",
            Mod::get()->getSettingValue<int64_t>("brush-object"),
            (a.x + b.x) / 2, (a.y + b.y) / 2 - 90.f,
            -std::atan2(dy, dx) * 180.f / 3.14159265f,
            (length + m_width / 2) / 30.f, m_width / 30.f,
            static_cast<int>(m_h > 180 ? m_h - 360 : m_h), m_s, m_v - 1.f);
        auto added = m_editor->createObjectsFromString(data, true, true);
        if (!added) return;
        for (auto obj : CCArrayExt<GameObject*>(added)) m_strokes.back().push_back(obj);
    }

    // The curve goes through the middle handle
    CCPoint onCurve(float t) {
        auto control = m_points[1] * 2.f - (m_points[0] + m_points[2]) * .5f;
        float u = 1.f - t;
        return m_points[0] * (u * u) + control * (2 * u * t) + m_points[2] * (t * t);
    }

    void showCurve() {
        m_preview->clear();
        if (m_count == 0) return;
        if (m_count == 1) {
            m_preview->drawDot(m_points[0], 6, {0, 1, 0, 1});
            return;
        }
        for (int i = 0; i < 24; i++) {
            m_preview->drawSegment(onCurve(i / 24.f), onCurve((i + 1) / 24.f), 1.f, {0, 1, 0, 1});
        }
        m_preview->drawDot(m_points[0], 6, {0, 1, 0, 1});
        m_preview->drawDot(m_points[1], 8, {1, 1, 0, 1});
        m_preview->drawDot(m_points[2], 6, {0, 1, 0, 1});
    }

    void clearCurve() {
        m_count = 0;
        m_grab = -1;
        m_preview->clear();
    }

    void placeCurve() {
        if (m_count < 2) return;
        float length = ccpDistance(m_points[0], m_points[1]) + ccpDistance(m_points[1], m_points[2]);
        int steps = std::clamp(static_cast<int>(length / 8), 4, 60);
        m_strokes.emplace_back();
        for (int i = 0; i < steps; i++) {
            this->segment(onCurve(i / (float)steps), onCurve((i + 1) / (float)steps));
        }
        if (m_strokes.back().empty()) m_strokes.pop_back();
        this->clearCurve();
    }

    float m_h = 0.f, m_s = 0.f, m_v = 1.f; // starts white
    int m_slider = -1;
    CCDrawNode* m_picker = nullptr;

    float barY(int i) { return 30.f + i * 24; }
    float barX() { return CCDirector::get()->getWinSize().width / 2 - 90; }

    ccColor4F toRGB(float h, float s, float v) {
        auto f = [&](float n) {
            float k = std::fmod(n + h / 60.f, 6.f);
            return v - v * s * std::max(0.f, std::min({k, 4 - k, 1.f}));
        };
        return {f(5), f(3), f(1), 1};
    }

    // Each bar shows what the color will be at that point
    void showPicker() {
        m_picker->clear();
        for (int bar = 0; bar < 3; bar++) {
            float y = barY(bar);
            for (int i = 0; i < 36; i++) {
                float t = i / 35.f;
                auto color = toRGB(bar == 0 ? t * 360 : m_h, bar == 1 ? t : m_s, bar == 2 ? t : m_v);
                m_picker->drawSegment({barX() + i * 5, y}, {barX() + i * 5 + 5, y}, 6, color);
            }
            float value = bar == 0 ? m_h / 360 : bar == 1 ? m_s : m_v;
            m_picker->drawDot({barX() + value * 180, y}, 9, {.5f, .5f, .5f, 1});
            m_picker->drawDot({barX() + value * 180, y}, 6, toRGB(m_h, m_s, m_v));
        }
        m_picker->drawDot({barX() + 215, barY(1)}, 18, toRGB(m_h, m_s, m_v));
    }

    void pick(float x) {
        float t = std::clamp((x - barX()) / 180.f, 0.f, 1.f);
        if (m_slider == 0) m_h = t * 360;
        else if (m_slider == 1) m_s = t;
        else m_v = t;
        this->showPicker();
    }

public:
    static DrawOverlay* create(LevelEditorLayer* editor) {
        auto ret = new DrawOverlay();
        if (ret->setup(editor)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool setup(LevelEditorLayer* editor) {
        if (!CCLayer::init()) return false;
        m_editor = editor;
        auto win = CCDirector::get()->getWinSize();
        m_preview = CCDrawNode::create();
        this->addChild(m_preview);
        char const* names[] = {"Brush", "Size", "Undo", "Done", "OK"};
        for (int i = 0; i < 5; i++) {
            auto button = ButtonSprite::create(names[i]);
            button->setScale(.6f);
            button->setPosition({win.width / 2 + (i - 2) * 62, win.height - 55});
            this->addChild(button);
            m_tools.push_back(button);
        }
        m_picker = CCDrawNode::create();
        this->addChild(m_picker);
        this->showPicker();
        this->setVisible(false);
        return true;
    }

    void open() {
        this->setVisible(true);
        this->setTouchEnabled(true);
    }

    void registerWithTouchDispatcher() override {
        CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -900, true);
    }

    void tool(int i) {
        if (i == 0) {
            m_mode = (m_mode + 1) % 3;
            char const* modes[] = {"Brush", "Line", "Curve"};
            static_cast<ButtonSprite*>(m_tools[0])->setString(modes[m_mode]);
            this->clearCurve();
        } else if (i == 1) {
            m_width = m_width >= 12.f ? 1.5f : m_width * 2;
            Notification::create(fmt::format("Толщина: {}", m_width))->show();
        } else if (i == 2) {
            if (m_strokes.empty()) return;
            for (auto& obj : m_strokes.back()) {
                if (m_editor->m_objects->containsObject(obj)) {
                    m_editor->removeObject(obj, true);
                }
            }
            m_strokes.pop_back();
        } else if (i == 4) {
            this->placeCurve();
        } else {
            this->clearCurve();
            this->setTouchEnabled(false);
            this->setVisible(false);
        }
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        m_drawing = false;
        m_slider = -1;
        for (int i = 0; i < 5; i++) {
            if (m_tools[i]->boundingBox().containsPoint(point)) {
                this->tool(i);
                return true;
            }
        }
        for (int i = 0; i < 3; i++) {
            if (std::abs(point.y - barY(i)) < 12 &&
                point.x > barX() - 10 && point.x < barX() + 190) {
                m_slider = i;
                this->pick(point.x);
                return true;
            }
        }
        if (m_mode == 2) {
            m_grab = -1;
            if (m_count == 0) {
                m_points[0] = point;
                m_count = 1;
            } else if (m_count == 1) {
                m_points[2] = point;
                m_points[1] = (m_points[0] + point) * .5f;
                m_count = 2;
            } else {
                float best = 30.f;
                for (int i = 0; i < 3; i++) {
                    float d = ccpDistance(point, m_points[i]);
                    if (d < best) {
                        best = d;
                        m_grab = i;
                    }
                }
            }
            this->showCurve();
            return true;
        }
        m_drawing = true;
        m_start = m_last = point;
        m_strokes.emplace_back();
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        if (m_slider >= 0) {
            this->pick(point.x);
            return;
        }
        if (m_mode == 2 && m_grab >= 0) {
            m_points[m_grab] = point;
            this->showCurve();
        }
        if (!m_drawing) return;
        if (m_mode == 1) {
            m_preview->clear();
            m_preview->drawSegment(m_start, point, 1.f, {0, 1, 0, 1});
        } else if (ccpDistance(m_last, point) >= 6.f) {
            this->segment(m_last, point);
            m_last = point;
        }
    }

    void ccTouchEnded(CCTouch* touch, CCEvent*) override {
        if (!m_drawing) return;
        this->segment(m_mode == 1 ? m_start : m_last, touch->getLocation());
        m_preview->clear();
        if (m_strokes.back().empty()) m_strokes.pop_back();
    }
};

class $modify(DrawEditorUI, EditorUI) {
    struct Fields { DrawOverlay* overlay = nullptr; };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("draw-menu"_spr);
        menu->setPosition({0, 0});
        auto sprite = ButtonSprite::create("Draw");
        sprite->setScale(.5f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(DrawEditorUI::onDraw));
        button->setPosition({win.width / 2 + 20, win.height - 20});
        menu->addChild(button);
        this->addChild(menu);

        auto overlay = DrawOverlay::create(editor);
        overlay->setID("draw-overlay"_spr);
        this->addChild(overlay, 999);
        m_fields->overlay = overlay;
        return true;
    }

    void onDraw(CCObject*) {
        this->deselectAll();
        if (m_fields->overlay) m_fields->overlay->open();
    }
};
