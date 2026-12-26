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
    std::vector<CCPoint> m_pts; // blue points
    std::vector<CCPoint> m_mid; // yellow point of every piece
    bool m_closed = false;
    bool m_moved = false;
    int m_blue = -1, m_yellow = -1; // point under the finger
    int m_detail = 12;              // straight parts in one piece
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

    // Same as selecting the line and pressing the chain button
    void linkStroke() {
        if (m_strokes.empty() || m_strokes.back().size() < 2) return;
        auto objects = CCArray::create();
        for (auto& obj : m_strokes.back()) objects->addObject(obj);
        auto ui = m_editor->m_editorUI;
        ui->deselectAll();
        ui->selectObjects(objects, true);
        ui->onGroupSticky(nullptr);
        ui->deselectAll();
    }

    // Piece i goes from blue point i to the next one through its yellow point
    CCPoint onCurve(size_t i, float t) {
        auto a = m_pts[i], b = m_pts[(i + 1) % m_pts.size()];
        auto control = m_mid[i] * 2.f - (a + b) * .5f;
        float u = 1.f - t;
        return a * (u * u) + control * (2 * u * t) + b * (t * t);
    }

    void showCurve() {
        m_preview->clear();
        for (size_t i = 0; i < m_mid.size(); i++) {
            for (int k = 0; k < m_detail; k++) {
                m_preview->drawSegment(onCurve(i, k / (float)m_detail),
                    onCurve(i, (k + 1) / (float)m_detail), 1.f, {0, 1, 0, 1});
            }
            m_preview->drawDot(m_mid[i], 5, {1, 1, 0, 1});
        }
        for (auto& p : m_pts) m_preview->drawDot(p, 6, {0, .6f, 1, 1});
    }

    void clearCurve() {
        m_pts.clear();
        m_mid.clear();
        m_closed = false;
        m_blue = m_yellow = -1;
        m_preview->clear();
    }

    void addPoint(CCPoint p) {
        if (m_closed) return;
        if (!m_pts.empty()) m_mid.push_back((m_pts.back() + p) * .5f);
        m_pts.push_back(p);
    }

    // Moving a blue point drags the neighbouring yellow ones along
    void moveBlue(int i, CCPoint p) {
        auto half = (p - m_pts[i]) * .5f;
        int n = m_pts.size();
        if (i < (int)m_mid.size()) m_mid[i] = m_mid[i] + half;
        int before = i > 0 ? i - 1 : (m_closed ? n - 1 : -1);
        if (before >= 0) m_mid[before] = m_mid[before] + half;
        m_pts[i] = p;
    }

    void undoPoint() {
        if (m_closed) {
            m_closed = false;
            m_mid.pop_back();
        } else {
            m_pts.pop_back();
            if (!m_mid.empty()) m_mid.pop_back();
        }
        this->showCurve();
    }

    void placeCurve() {
        if (m_mid.empty()) return;
        m_strokes.emplace_back();
        for (size_t i = 0; i < m_mid.size(); i++) {
            for (int k = 0; k < m_detail; k++) {
                this->segment(onCurve(i, k / (float)m_detail), onCurve(i, (k + 1) / (float)m_detail));
            }
        }
        this->linkStroke();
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
        float d = barX() + (m_detail - 2) / 30.f * 180;
        m_picker->drawSegment({barX(), barY(3)}, {barX() + 180, barY(3)}, 3, {.3f, .3f, .3f, 1});
        m_picker->drawDot({d, barY(3)}, 9, {0, 1, 0, 1});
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
        else if (m_slider == 2) m_v = t;
        else {
            m_detail = 2 + static_cast<int>(t * 30);
            this->showCurve();
        }
        this->showPicker();
    }

    std::vector<CCNode*> m_nav; // camera up, down, left, right, hide menu
    bool m_hidden = false;

    void setupNav() {
        auto win = CCDirector::get()->getWinSize();
        float x = 75, y = win.height / 2;
        CCPoint places[] = {{x, y + 32}, {x, y - 32}, {x - 30, y}, {x + 30, y}, {win.width - 65, y}};
        char const* names[] = {"^", "v", "<", ">", "Hide"};
        for (int i = 0; i < 5; i++) {
            auto button = ButtonSprite::create(names[i]);
            button->setScale(.55f);
            button->setPosition(places[i]);
            this->addChild(button);
            m_nav.push_back(button);
        }
    }

    bool navTouch(CCPoint point) {
        int i = 0;
        while (i < 5 && !m_nav[i]->boundingBox().containsPoint(point)) i++;
        if (i == 5) return false;
        if (i == 4) {
            m_hidden = !m_hidden;
            for (auto child : CCArrayExt<CCNode*>(this->getChildren())) {
                bool stays = child == m_preview;
                for (auto button : m_nav) stays = stays || child == button;
                if (!stays) child->setVisible(!m_hidden);
            }
            static_cast<ButtonSprite*>(m_nav[4])->setString(m_hidden ? "Menu" : "Hide");
            return true;
        }
        // The level moves opposite to the camera
        CCPoint moves[] = {{0, -60}, {0, 60}, {60, 0}, {-60, 0}};
        auto layer = m_editor->m_objectLayer;
        layer->setPosition(layer->getPosition() + moves[i]);
        for (auto& p : m_pts) p = p + moves[i];
        for (auto& p : m_mid) p = p + moves[i];
        this->showCurve();
        return true;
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
        auto label = CCLabelBMFont::create("Detail", "bigFont.fnt");
        label->setScale(.3f);
        label->setPosition({barX() - 30, barY(3)});
        this->addChild(label);
        this->setupNav();
        this->setVisible(false);
        return true;
    }

    void open() {
        // Make the overlay match the screen, so buttons are drawn where they react
        auto parent = this->getParent();
        auto zero = parent->convertToNodeSpace({0, 0});
        auto unit = parent->convertToNodeSpace({1, 1}) - zero;
        this->setAnchorPoint({0, 0});
        this->setScaleX(unit.x);
        this->setScaleY(unit.y);
        this->setPosition(zero);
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
            if (!m_pts.empty()) return this->undoPoint();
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
        m_blue = m_yellow = -1;
        m_moved = true;
        if (this->navTouch(point)) return true;
        for (int i = 0; i < 5; i++) {
            if (!m_hidden && m_tools[i]->boundingBox().containsPoint(point)) {
                this->tool(i);
                return true;
            }
        }
        for (int i = 0; i < 4; i++) {
            if (!m_hidden && std::abs(point.y - barY(i)) < 12 &&
                point.x > barX() - 10 && point.x < barX() + 190) {
                m_slider = i;
                this->pick(point.x);
                return true;
            }
        }
        if (m_mode == 2) {
            m_blue = m_yellow = -1;
            m_moved = false;
            m_start = point;
            float best = 18.f;
            for (size_t i = 0; i < m_pts.size(); i++) {
                float d = ccpDistance(point, m_pts[i]);
                if (d < best) { best = d; m_blue = i; }
            }
            for (size_t i = 0; i < m_mid.size(); i++) {
                float d = ccpDistance(point, m_mid[i]);
                if (d < best) { best = d; m_yellow = i; m_blue = -1; }
            }
            if (m_blue < 0 && m_yellow < 0) this->addPoint(point);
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
        if (m_mode == 2) {
            if (ccpDistance(point, m_start) > 5.f) m_moved = true;
            if (!m_moved) return;
            if (m_yellow >= 0) m_mid[m_yellow] = point;
            else if (m_blue >= 0) this->moveBlue(m_blue, point);
            this->showCurve();
            return;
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
        // A tap on the first blue point closes the shape
        if (m_mode == 2 && m_blue == 0 && !m_moved && !m_closed && m_pts.size() > 2) {
            m_mid.push_back((m_pts.back() + m_pts.front()) * .5f);
            m_closed = true;
            m_blue = -1;
            this->showCurve();
        }
        if (!m_drawing) return;
        this->segment(m_mode == 1 ? m_start : m_last, touch->getLocation());
        m_preview->clear();
        this->linkStroke();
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
