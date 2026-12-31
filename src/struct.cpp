#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

// Window with a 30x30 grid. One cell is one block, lines snap to half blocks
class StructOverlay : public CCLayer {
    struct Line { CCPoint a, b; }; // in cells

    LevelEditorLayer* m_editor = nullptr;
    CCDrawNode* m_draw = nullptr;
    std::vector<CCNode*> m_tools;
    std::vector<Line> m_lines;
    CCRect m_area;
    CCPoint m_camera{0, 0}; // cell in the bottom left corner
    CCPoint m_start, m_end, m_last;
    float m_zoom = 24.f; // screen size of one cell
    int m_tool = 0;      // 0 = pencil, 1 = eraser, 2 = move
    bool m_drawing = false;

    CCPoint toCell(CCPoint p) { return m_camera + (p - m_area.origin) / m_zoom; }
    CCPoint toScreen(CCPoint c) { return m_area.origin + (c - m_camera) * m_zoom; }
    CCPoint snap(CCPoint c) {
        return {std::clamp(std::round(c.x * 2) / 2, 0.f, 30.f),
                std::clamp(std::round(c.y * 2) / 2, 0.f, 30.f)};
    }

    // Draws only the part of a line that is inside the window
    void clipped(CCPoint a, CCPoint b, float width, ccColor4F color) {
        auto d = b - a;
        float from = 0, to = 1;
        float p[] = {-d.x, d.x, -d.y, d.y};
        float q[] = {a.x - m_area.getMinX(), m_area.getMaxX() - a.x,
                     a.y - m_area.getMinY(), m_area.getMaxY() - a.y};
        for (int i = 0; i < 4; i++) {
            if (p[i] == 0) { if (q[i] < 0) return; continue; }
            float t = q[i] / p[i];
            if (p[i] < 0) from = std::max(from, t);
            else to = std::min(to, t);
        }
        if (from > to) return;
        m_draw->drawSegment(a + d * from, a + d * to, width, color);
    }

    void redraw() {
        m_draw->clear();
        CCPoint box[4] = {
            {m_area.getMinX(), m_area.getMinY()}, {m_area.getMaxX(), m_area.getMinY()},
            {m_area.getMaxX(), m_area.getMaxY()}, {m_area.getMinX(), m_area.getMaxY()}
        };
        m_draw->drawPolygon(box, 4, {.95f, .95f, .95f, 1}, 2.f, {0, 0, 0, 1});
        for (int i = 0; i <= 30; i++) {
            ccColor4F grey = {.75f, .75f, .75f, 1};
            clipped(toScreen(ccp(i, 0)), toScreen(ccp(i, 30)), .5f, grey);
            clipped(toScreen(ccp(0, i)), toScreen(ccp(30, i)), .5f, grey);
        }
        for (auto& line : m_lines) {
            clipped(toScreen(line.a), toScreen(line.b), 2.f, {0, .45f, 1, 1});
        }
        if (m_drawing) clipped(toScreen(m_start), toScreen(m_end), 2.f, {0, .8f, 0, 1});
    }

    void erase(CCPoint c) {
        std::erase_if(m_lines, [&](Line const& line) {
            auto d = line.b - line.a;
            float length = d.x * d.x + d.y * d.y;
            auto v = c - line.a;
            float t = std::clamp((v.x * d.x + v.y * d.y) / length, 0.f, 1.f);
            return ccpDistance(c, line.a + d * t) < .35f;
        });
    }

    void build() {
        if (m_lines.empty()) return;
        float minX = 30, minY = 30;
        for (auto& line : m_lines) {
            minX = std::min({minX, line.a.x, line.b.x});
            minY = std::min({minY, line.a.y, line.b.y});
        }
        // The structure starts at the middle of the screen, on the block grid
        auto win = CCDirector::get()->getWinSize();
        auto middle = m_editor->m_objectLayer->convertToNodeSpace({win.width / 2, win.height / 2});
        float baseX = std::floor(middle.x / 30) * 30;
        float baseY = std::max(0.f, std::floor((middle.y - 90) / 30) * 30);

        std::string data;
        for (auto& line : m_lines) {
            auto a = (line.a - ccp(minX, minY)) * 30.f;
            auto b = (line.b - ccp(minX, minY)) * 30.f;
            auto d = b - a;
            data += fmt::format("1,211,2,{},3,{},6,{},128,{},129,{},21,1011;",
                baseX + (a.x + b.x) / 2, baseY + (a.y + b.y) / 2,
                -std::atan2(d.y, d.x) * 180.f / 3.14159265f,
                (ccpLength(d) + 1.5f) / 30.f, 1.5f / 30.f);
        }
        auto added = m_editor->createObjectsFromString(data, true, true);
        if (!added) return;
        auto ui = m_editor->m_editorUI;
        ui->deselectAll();
        ui->selectObjects(added, true);
        ui->onGroupSticky(nullptr);
        ui->deselectAll();
        Notification::create("100% Completed!")->show();
        this->close();
    }

    void close() {
        this->setTouchEnabled(false);
        this->setVisible(false);
    }

public:
    static StructOverlay* create(LevelEditorLayer* editor) {
        auto ret = new StructOverlay();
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
        m_area = CCRect(90, 55, win.width - 180, win.height - 80);
        m_draw = CCDrawNode::create();
        this->addChild(m_draw);
        float left = 48, right = win.width - 48, mid = win.width / 2, top = win.height - 60;
        CCPoint places[] = {{left, top - 30}, {left, top - 80},
            {right, top}, {right, top - 50}, {right, top - 100},
            {mid - 80, 28}, {mid, 28}, {mid + 80, 28}};
        char const* names[] = {"+", "-", "Pen", "Erase", "Move", "Build", "Clear", "Close"};
        for (int i = 0; i < 8; i++) {
            auto button = ButtonSprite::create(names[i]);
            button->setScale(.6f);
            button->setPosition(places[i]);
            this->addChild(button);
            m_tools.push_back(button);
        }
        this->setVisible(false);
        return true;
    }

    void open() {
        auto parent = this->getParent();
        auto zero = parent->convertToNodeSpace({0, 0});
        auto unit = parent->convertToNodeSpace({1, 1}) - zero;
        this->setAnchorPoint({0, 0});
        this->setScaleX(unit.x);
        this->setScaleY(unit.y);
        this->setPosition(zero);
        this->tool(2 + m_tool); // highlights the current tool
        this->redraw();
        this->setVisible(true);
        this->setTouchEnabled(true);
    }

    void registerWithTouchDispatcher() override {
        CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -900, true);
    }

    void tool(int i) {
        if (i < 2) m_zoom = std::clamp(m_zoom * (i == 0 ? 1.25f : .8f), 8.f, 48.f);
        else if (i < 5) {
            m_tool = i - 2;
            for (int k = 2; k < 5; k++) {
                static_cast<ButtonSprite*>(m_tools[k])->setColor(k == i ? ccc3(80, 255, 80) : ccc3(255, 255, 255));
            }
        }
        else if (i == 5) return this->build();
        else if (i == 6) m_lines.clear();
        else return this->close();
        this->redraw();
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        m_drawing = false;
        m_last = point;
        for (int i = 0; i < 8; i++) {
            if (m_tools[i]->boundingBox().containsPoint(point)) {
                m_last = ccp(-1, -1); // this touch belongs to a button
                this->tool(i);
                return true;
            }
        }
        if (!m_area.containsPoint(point)) {
            m_last = ccp(-1, -1);
            return true;
        }
        if (m_tool == 0) {
            m_start = m_end = snap(toCell(point));
            m_drawing = true;
        }
        if (m_tool == 1) this->erase(toCell(point));
        this->redraw();
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        if (m_last.x < 0) return;
        auto point = touch->getLocation();
        if (m_tool == 0) m_end = snap(toCell(point));
        if (m_tool == 1) this->erase(toCell(point));
        if (m_tool == 2) m_camera = m_camera - (point - m_last) / m_zoom;
        m_last = point;
        this->redraw();
    }

    void ccTouchEnded(CCTouch*, CCEvent*) override {
        if (m_drawing && ccpDistance(m_start, m_end) > 0) m_lines.push_back({m_start, m_end});
        m_drawing = false;
        this->redraw();
    }
};

class $modify(StructEditorUI, EditorUI) {
    struct Fields { StructOverlay* overlay = nullptr; };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("struct-menu"_spr);
        menu->setPosition({0, 0});
        auto sprite = ButtonSprite::create("Struct");
        sprite->setScale(.5f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(StructEditorUI::onStruct));
        button->setPosition({win.width / 2 + 120, win.height - 20});
        menu->addChild(button);
        this->addChild(menu);

        auto overlay = StructOverlay::create(editor);
        overlay->setID("struct-overlay"_spr);
        this->addChild(overlay, 1001);
        m_fields->overlay = overlay;
        return true;
    }

    void onStruct(CCObject*) {
        this->deselectAll();
        if (m_fields->overlay) m_fields->overlay->open();
    }
};
