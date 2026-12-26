#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/async.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

// The reference picture is one sprite in the level view, not a level object
class TraceOverlay : public CCLayer {
    LevelEditorLayer* m_editor = nullptr;
    Ref<CCSprite> m_sprite;
    Ref<CCImage> m_image;
    std::vector<Ref<GameObject>> m_added;
    std::vector<CCNode*> m_tools;
    CCDrawNode* m_bar = nullptr;
    CCPoint m_last;
    float m_blocks = 8.f; // picture height in blocks
    float m_detail = .5f; // 0 = few long lines, 1 = many angles
    int m_drag = -1;      // 0 = picture, 1 = size, 2 = detail

    float barX() { return CCDirector::get()->getWinSize().width / 2 - 90; }
    CCPoint toLevel(CCPoint p) { return m_editor->m_objectLayer->convertToNodeSpace(p); }

    void resize() {
        if (m_sprite) m_sprite->setScale(m_blocks * 30 / m_sprite->getContentSize().height);
        m_bar->clear();
        float values[] = {(m_blocks - 2) / 28, m_detail};
        for (int i = 0; i < 2; i++) {
            float y = 30 + i * 28;
            m_bar->drawSegment({barX(), y}, {barX() + 180, y}, 3, {.3f, .3f, .3f, 1});
            m_bar->drawDot({barX() + values[i] * 180, y}, 9, {0, 1, 0, 1});
        }
    }

    void removeReference() {
        if (m_sprite) m_sprite->removeFromParent();
        m_sprite = nullptr;
        m_image = nullptr;
    }

    void load(asp::fs::Path const& path) {
        auto image = new CCImage();
        if (!image->initWithImageFile(std::string(path.string()).c_str(), CCImage::kFmtPng)) {
            image->release();
            Notification::create("Не удалось открыть PNG")->show();
            return;
        }
        auto texture = new CCTexture2D();
        texture->initWithImage(image);
        this->removeReference();
        m_image = image;
        m_sprite = CCSprite::createWithTexture(texture);
        texture->release();
        image->release();
        auto win = CCDirector::get()->getWinSize();
        m_sprite->setPosition(toLevel({win.width / 2, win.height / 2}));
        m_sprite->setOpacity(140);
        m_editor->m_objectLayer->addChild(m_sprite, 1000);
        this->resize();
    }

    void pickFile() {
        file::FilePickOptions options;
        options.filters.push_back({"PNG", {"*.png"}});
        async::spawn(
            file::pick(file::PickMode::OpenFile, options),
            [self = Ref(this)](auto result) {
                auto path = std::move(result).unwrapOr(std::nullopt);
                if (path && self->getParent()) self->load(*path);
            });
    }

    void removeTrace() {
        for (auto& obj : m_added) {
            if (m_editor->m_objects->containsObject(obj)) m_editor->removeObject(obj, true);
        }
        m_added.clear();
    }

    // Ramer-Douglas-Peucker: keeps only the corners that matter
    static void simplify(std::vector<CCPoint> const& path, size_t a, size_t b,
                         float limit, std::vector<CCPoint>& out) {
        float worst = 0;
        size_t index = a;
        auto ab = path[b] - path[a];
        float length = ccpLength(ab);
        for (size_t i = a + 1; i < b; i++) {
            auto ap = path[i] - path[a];
            float d = length > 0 ? std::abs(ab.x * ap.y - ab.y * ap.x) / length : ccpLength(ap);
            if (d > worst) { worst = d; index = i; }
        }
        if (worst > limit) {
            simplify(path, a, index, limit, out);
            simplify(path, index, b, limit, out);
        } else {
            out.push_back(path[b]);
        }
    }

    // Black pixels -> one-pixel skeleton -> paths -> rotated straight lines
    void trace() {
        if (!m_sprite) return;
        this->removeTrace();
        int w = m_image->getWidth(), h = m_image->getHeight();
        int channels = m_image->hasAlpha() ? 4 : 3;
        auto pixels = m_image->getData();
        int rows = std::min(h, 200);
        int cols = std::max(1, w * rows / h);
        if (cols > 600) return Notification::create("Картинка слишком широкая")->show();
        float cell = m_blocks * 30 / rows;
        float left = m_sprite->getPositionX() - cols * cell / 2;
        float top = m_sprite->getPositionY() + rows * cell / 2;

        int W = cols + 2, H = rows + 2; // empty border around the picture
        std::vector<char> grid(W * H, 0);
        int area = 0;
        for (int y = 0; y < rows; y++) {
            for (int x = 0; x < cols; x++) {
                auto p = pixels + ((y * h / rows) * w + x * w / cols) * channels;
                if (channels == 4 && p[3] < 128) continue;
                if (p[0] + p[1] + p[2] >= 240) continue;
                grid[(y + 1) * W + x + 1] = 1;
                area++;
            }
        }
        if (!area) return Notification::create("Чёрный контур не найден")->show();

        // Neighbours clockwise, starting from the top one
        int near[] = {-W, -W + 1, 1, W + 1, W, W - 1, -1, -W - 1};

        // Zhang-Suen thinning
        bool changed = true;
        while (changed) {
            changed = false;
            for (int step = 0; step < 2; step++) {
                std::vector<int> drop;
                for (int i = W; i < W * (H - 1); i++) {
                    if (!grid[i]) continue;
                    int n[8], filled = 0, turns = 0;
                    for (int k = 0; k < 8; k++) filled += n[k] = grid[i + near[k]];
                    for (int k = 0; k < 8; k++) turns += !n[k] && n[(k + 1) % 8];
                    if (filled < 2 || filled > 6 || turns != 1) continue;
                    if (step == 0 && ((n[0] && n[2] && n[4]) || (n[2] && n[4] && n[6]))) continue;
                    if (step == 1 && ((n[0] && n[2] && n[6]) || (n[0] && n[4] && n[6]))) continue;
                    drop.push_back(i);
                }
                for (int i : drop) grid[i] = 0;
                if (!drop.empty()) changed = true;
            }
        }

        int thin = std::count(grid.begin(), grid.end(), 1);
        if (!thin) return;
        float thick = std::clamp(cell * area / thin, 1.f, 5.f);
        std::vector<char> used(W * H, 0);
        auto point = [&](int i) {
            return ccp(i % W - .5f, i / W - .5f);
        };

        std::string data;
        int count = 0;
        float limit = 5.f - 4.f * m_detail;
        // First pass starts at line ends, second pass picks up closed loops
        for (int pass = 0; pass < 2; pass++) {
            for (int i = W; i < W * (H - 1); i++) {
                if (!grid[i] || used[i]) continue;
                if (pass == 0) {
                    int links = 0;
                    for (int d : near) links += grid[i + d];
                    if (links != 1) continue;
                }
                std::vector<int> ids;
                // Join with an already drawn line, if one touches the start
                for (int d : near) {
                    if (used[i + d]) { ids.push_back(i + d); break; }
                }
                for (int at = i; at >= 0;) {
                    used[at] = 1;
                    ids.push_back(at);
                    int next = -1;
                    // straight neighbours first, then diagonal ones
                    for (int k : {0, 2, 4, 6, 1, 3, 5, 7}) {
                        int j = at + near[k];
                        if (grid[j] && !used[j]) { next = j; break; }
                    }
                    at = next;
                }
                if (ids.size() > 3) {
                    int end = ids.back(), prev = ids[ids.size() - 2];
                    for (int d : near) {
                        int j = end + d;
                        if (used[j] && j != prev && j != ids[ids.size() - 3]) {
                            ids.push_back(j);
                            break;
                        }
                    }
                }
                if (ids.size() < 5) continue; // tiny spurs are noise

                std::vector<CCPoint> path;
                for (int id : ids) path.push_back(point(id));
                // Smooth out the pixel staircase, ends stay in place
                for (int round = 0; round < 3; round++) {
                    auto old = path;
                    for (size_t n = 1; n + 1 < path.size(); n++) {
                        path[n] = (old[n - 1] + old[n] * 2.f + old[n + 1]) * .25f;
                    }
                }
                std::vector<CCPoint> corners = {path[0]};
                // A closed loop is split in half, otherwise it has no baseline
                size_t middle = path.size() / 2;
                simplify(path, 0, middle, limit, corners);
                simplify(path, middle, path.size() - 1, limit, corners);

                for (size_t c = 1; c < corners.size(); c++) {
                    auto from = corners[c - 1], to = corners[c];
                    float dx = (to.x - from.x) * cell, dy = (from.y - to.y) * cell;
                    float length = std::sqrt(dx * dx + dy * dy);
                    if (length <= 0) continue;
                    data += fmt::format("1,211,2,{},3,{},6,{},128,{},129,{},21,1011,41,1,43,0a0a-1a1a1;",
                        left + (from.x + to.x) / 2 * cell, top - (from.y + to.y) / 2 * cell - 90.f,
                        -std::atan2(dy, dx) * 180.f / 3.14159265f,
                        (length + thick / 2) / 30.f, thick / 30.f);
                    count++;
                }
            }
        }
        if (!count) return;
        if (count > 3000) return Notification::create("Слишком много линий, убавьте Detail")->show();
        auto added = m_editor->createObjectsFromString(data, true, true);
        if (!added) return;
        for (auto obj : CCArrayExt<GameObject*>(added)) m_added.push_back(obj);
        m_sprite->setVisible(false);
        // Link the whole outline, like the chain button does
        auto ui = m_editor->m_editorUI;
        ui->deselectAll();
        ui->selectObjects(added, true);
        ui->onGroupSticky(nullptr);
        ui->deselectAll();
        Notification::create(fmt::format("Линий: {}", count))->show();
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
                bool stays = false;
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
        return true;
    }

public:
    static TraceOverlay* create(LevelEditorLayer* editor) {
        auto ret = new TraceOverlay();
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
        m_bar = CCDrawNode::create();
        this->addChild(m_bar);
        char const* labels[] = {"Size", "Detail"};
        for (int i = 0; i < 2; i++) {
            auto label = CCLabelBMFont::create(labels[i], "bigFont.fnt");
            label->setScale(.35f);
            label->setPosition({barX() - 35, 30.f + i * 28});
            this->addChild(label);
        }
        char const* names[] = {"Open", "Trace", "Undo", "Delete", "Done"};
        for (int i = 0; i < 5; i++) {
            auto button = ButtonSprite::create(names[i]);
            button->setScale(.6f);
            button->setPosition({win.width / 2 + (i - 2) * 68, win.height - 55});
            this->addChild(button);
            m_tools.push_back(button);
        }
        this->resize();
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
        if (m_sprite) m_sprite->setVisible(true);
        this->setVisible(true);
        this->setTouchEnabled(true);
    }

    void registerWithTouchDispatcher() override {
        CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -900, true);
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        m_drag = -1;
        if (this->navTouch(point)) return true;
        for (int i = 0; i < 5; i++) {
            if (m_hidden || !m_tools[i]->boundingBox().containsPoint(point)) continue;
            if (i == 0) this->pickFile();
            if (i == 1) this->trace();
            if (i == 2) this->removeTrace();
            if (i == 3) this->removeReference();
            if (i == 4) {
                this->setTouchEnabled(false);
                this->setVisible(false);
            }
            return true;
        }
        m_drag = m_hidden ? 0 : std::abs(point.y - 30) < 14 ? 1 : std::abs(point.y - 58) < 14 ? 2 : 0;
        m_last = point;
        this->ccTouchMoved(touch, nullptr);
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        if (m_drag > 0) {
            float t = std::clamp((point.x - barX()) / 180.f, 0.f, 1.f);
            if (m_drag == 1) m_blocks = 2 + 28 * t;
            else m_detail = t;
            this->resize();
        } else if (m_drag == 0 && m_sprite) {
            m_sprite->setPosition(m_sprite->getPosition() + (toLevel(point) - toLevel(m_last)));
        }
        m_last = point;
    }
};

class $modify(TraceEditorUI, EditorUI) {
    struct Fields { TraceOverlay* overlay = nullptr; };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("trace-menu"_spr);
        menu->setPosition({0, 0});
        auto sprite = ButtonSprite::create("Ref");
        sprite->setScale(.5f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(TraceEditorUI::onRef));
        button->setPosition({win.width / 2 + 68, win.height - 20});
        menu->addChild(button);
        this->addChild(menu);

        auto overlay = TraceOverlay::create(editor);
        overlay->setID("trace-overlay"_spr);
        this->addChild(overlay, 998);
        m_fields->overlay = overlay;
        return true;
    }

    void onRef(CCObject*) {
        this->deselectAll();
        if (m_fields->overlay) m_fields->overlay->open();
    }
};
