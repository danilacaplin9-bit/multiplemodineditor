#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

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
    struct Spike { CCPoint at; float size; int angle; }; // at = bottom left cell corner
    std::vector<Spike> m_spikes;
    bool m_mini = false;
    int m_picked = 0; // id of the object that was selected in the editor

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
        for (auto& spike : m_spikes) {
            auto center = spike.at + ccp(spike.size, spike.size) * .5f;
            // corners around the center, turned clockwise by the angle
            CCPoint shape[3] = {{-.5f, -.5f}, {0, .5f}, {.5f, -.5f}};
            for (auto& p : shape) {
                for (int a = 0; a < spike.angle; a += 90) p = ccp(p.y, -p.x);
                p = toScreen(center + p * spike.size);
            }
            for (int i = 0; i < 3; i++) clipped(shape[i], shape[(i + 1) % 3], 1.5f, {.9f, 0, 0, 1});
        }
        if (m_drawing) clipped(toScreen(m_start), toScreen(m_end), 2.f, {0, .8f, 0, 1});
    }

    void erase(CCPoint c) {
        std::erase_if(m_spikes, [&](Spike const& spike) {
            return CCRect(spike.at.x, spike.at.y, spike.size, spike.size).containsPoint(c);
        });
        std::erase_if(m_lines, [&](Line const& line) {
            auto d = line.b - line.a;
            float length = d.x * d.x + d.y * d.y;
            auto v = c - line.a;
            float t = std::clamp((v.x * d.x + v.y * d.y) / length, 0.f, 1.f);
            return ccpDistance(c, line.a + d * t) < .35f;
        });
    }

    void placeSpike(CCPoint c) {
        float size = m_mini ? .5f : 1.f;
        CCPoint at = ccp(std::floor(c.x / size) * size, std::floor(c.y / size) * size);
        if (at.x < 0 || at.y < 0 || at.x >= 30 || at.y >= 30) return;
        for (auto& spike : m_spikes) {
            if (spike.at.equals(at) && spike.size == size) {
                spike.angle = (spike.angle + 90) % 360;
                return;
            }
        }
        m_spikes.push_back({at, size, 0});
    }

    void highlight() {
        int active = m_tool == 3 ? 10 : 2 + m_tool;
        for (int k : {2, 3, 4, 10}) {
            static_cast<ButtonSprite*>(m_tools[k])->setColor(k == active ? ccc3(80, 255, 80) : ccc3(255, 255, 255));
        }
        static_cast<ButtonSprite*>(m_tools[10])->setString(m_mini ? "Mini" : "Spike");
    }

    void build() {
        if (m_lines.empty() && m_spikes.empty()) return;
        float minX = 30, minY = 30;
        for (auto& line : m_lines) {
            minX = std::min({minX, line.a.x, line.b.x});
            minY = std::min({minY, line.a.y, line.b.y});
        }
        for (auto& spike : m_spikes) {
            minX = std::min(minX, std::floor(spike.at.x));
            minY = std::min(minY, std::floor(spike.at.y));
        }
        // The structure starts at the middle of the screen, on the block grid
        auto win = CCDirector::get()->getWinSize();
        auto middle = m_editor->m_objectLayer->convertToNodeSpace({win.width / 2, win.height / 2});
        float baseX = std::floor(middle.x / 30) * 30;
        float baseY = std::max(0.f, std::floor((middle.y - 90) / 30) * 30);

        int edge = Mod::get()->getSavedValue<int>("edge-id", 0);
        int corner = Mod::get()->getSavedValue<int>("corner-id", 0);
        if (!m_lines.empty() && (!edge || !corner)) {
            Notification::create("Сначала задайте =Line и =Corner")->show();
            return;
        }

        // Everything below is counted in half blocks (15 units)
        std::string data;
        auto put = [&](int id, float x, float y, int angle, float scale) {
            data += fmt::format("1,{},2,{},3,{},6,{},128,{},129,{};",
                id, baseX + x, baseY + y, angle, scale, scale);
        };
        // k = 2 are normal blocks, k = 1 are small ones
        for (int k : {2, 1}) {
            std::set<std::pair<int, int>> flat, tall; // unit edges, by their start
            for (auto& line : m_lines) {
                int x1 = std::lround((line.a.x - minX) * 2), y1 = std::lround((line.a.y - minY) * 2);
                int x2 = std::lround((line.b.x - minX) * 2), y2 = std::lround((line.b.y - minY) * 2);
                // drawn coordinates decide the size, not the shifted ones
                bool half = false;
                for (float v : {line.a.x, line.a.y, line.b.x, line.b.y}) half = half || v != std::floor(v);
                if (half != (k == 1)) continue;
                if (y1 == y2) {
                    for (int x = std::min(x1, x2); x < std::max(x1, x2); x += k) flat.insert({x, y1});
                } else if (x1 == x2) {
                    for (int y = std::min(y1, y2); y < std::max(y1, y2); y += k) tall.insert({x1, y});
                } else {
                    // slanted lines stay thin lines
                    float dx = (x2 - x1) * 15.f, dy = (y2 - y1) * 15.f;
                    data += fmt::format("1,211,2,{},3,{},6,{},128,{},129,0.05;",
                        baseX + (x1 + x2) * 7.5f, baseY + (y1 + y2) * 7.5f,
                        -std::atan2(dy, dx) * 180.f / 3.14159265f,
                        std::sqrt(dx * dx + dy * dy) / 30.f);
                }
            }

            // Flood from outside: what it can't reach is inside a shape
            std::set<std::pair<int, int>> outside;
            std::vector<std::pair<int, int>> queue = {{-2 * k, -2 * k}};
            while (!queue.empty()) {
                auto [x, y] = queue.back();
                queue.pop_back();
                if (x < -2 * k || y < -2 * k || x > 64 || y > 64) continue;
                if (!outside.insert({x, y}).second) continue;
                if (!tall.count({x, y})) queue.push_back({x - k, y});
                if (!tall.count({x + k, y})) queue.push_back({x + k, y});
                if (!flat.count({x, y})) queue.push_back({x, y - k});
                if (!flat.count({x, y + k})) queue.push_back({x, y + k});
            }
            auto inside = [&](int x, int y) { return !outside.count({x, y}); };

            // Which sides of every block have a line: 1 top, 2 right, 4 bottom, 8 left
            std::map<std::pair<int, int>, int> blocks;
            for (auto [x, y] : flat) {
                // the block is under the line, unless only the upper one is inside
                if (inside(x, y) && !inside(x, y - k)) blocks[{x, y}] |= 4;
                else blocks[{x, y - k}] |= 1;
            }
            for (auto [x, y] : tall) {
                if (inside(x - k, y) && !inside(x, y)) blocks[{x - k, y}] |= 2;
                else blocks[{x, y}] |= 8;
            }

            float scale = k / 2.f;
            for (auto [cell, sides] : blocks) {
                float x = cell.first * 15.f + k * 7.5f, y = cell.second * 15.f + k * 7.5f;
                int left = sides;
                // corner sample has lines on top and left
                int pairs[] = {9, 3, 6, 12};
                for (int n = 0; n < 4; n++) {
                    if ((left & pairs[n]) == pairs[n]) {
                        put(corner, x, y, n * 90, scale);
                        left &= ~pairs[n];
                    }
                }
                // edge sample has its line on top
                for (int n = 0; n < 4; n++) {
                    if (left & (1 << n)) put(edge, x, y, n * 90, scale);
                }
            }
        }
        for (auto& spike : m_spikes) {
            put(8, (spike.at.x - minX + spike.size / 2) * 30, (spike.at.y - minY + spike.size / 2) * 30,
                spike.angle, spike.size);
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
            {mid - 80, 28}, {mid, 28}, {mid + 80, 28}, {left, top - 130}, {left, top - 175}, {right, top - 150}};
        char const* names[] = {"+", "-", "Pen", "Erase", "Move", "Build", "Clear", "Close", "=Line", "=Corner", "Spike"};
        for (int i = 0; i < 11; i++) {
            auto button = ButtonSprite::create(names[i]);
            button->setScale(.6f);
            button->setPosition(places[i]);
            this->addChild(button);
            m_tools.push_back(button);
        }
        this->setVisible(false);
        return true;
    }

    void open(int picked) {
        m_picked = picked;
        auto parent = this->getParent();
        auto zero = parent->convertToNodeSpace({0, 0});
        auto unit = parent->convertToNodeSpace({1, 1}) - zero;
        this->setAnchorPoint({0, 0});
        this->setScaleX(unit.x);
        this->setScaleY(unit.y);
        this->setPosition(zero);
        this->highlight();
        this->redraw();
        this->setVisible(true);
        this->setTouchEnabled(true);
    }

    void registerWithTouchDispatcher() override {
        CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -900, true);
    }

    void tool(int i) {
        if (i == 10) {
            if (m_tool == 3) m_mini = !m_mini; // second press switches the size
            m_tool = 3;
            return this->highlight();
        }
        if (i >= 8) {
            if (!m_picked) {
                Notification::create("Выделите объект и откройте Struct заново")->show();
                return;
            }
            Mod::get()->setSavedValue(i == 8 ? "edge-id" : "corner-id", m_picked);
            Notification::create(fmt::format("Сохранено: объект {}", m_picked))->show();
            return;
        }
        if (i < 2) m_zoom = std::clamp(m_zoom * (i == 0 ? 1.25f : .8f), 8.f, 48.f);
        else if (i < 5) {
            m_tool = i - 2;
            this->highlight();
        }
        else if (i == 5) return this->build();
        else if (i == 6) { m_lines.clear(); m_spikes.clear(); }
        else return this->close();
        this->redraw();
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        m_drawing = false;
        m_last = point;
        for (int i = 0; i < 11; i++) {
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
        if (m_tool == 3) this->placeSpike(toCell(point));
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
        int picked = m_selectedObject ? m_selectedObject->m_objectID : 0;
        this->deselectAll();
        if (m_fields->overlay) m_fields->overlay->open(picked);
    }
};
