#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <algorithm>

using namespace geode::prelude;

class $modify(AIEditorUI, EditorUI) {
    struct Fields {
        std::vector<std::string> chat;
        std::vector<Ref<CCArray>> batches; // objects added by each AI reply
        async::TaskHolder<web::WebResponse> task;
        bool busy = false;
    };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("ai-menu"_spr);
        menu->setPosition({0, 0});
        auto sprite = ButtonSprite::create("AI");
        sprite->setScale(.5f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(AIEditorUI::onAI));
        button->setPosition({win.width / 2 - 30, win.height - 20});
        menu->addChild(button);
        this->addChild(menu);
        return true;
    }

    void onAI(CCObject*);
    void say(std::string const& line);

    void send(std::string const& text) {
        auto f = m_fields.self();
        if (f->busy) return;
        auto key = Mod::get()->getSettingValue<std::string>("api-key");
        if (key.empty()) return say("Впишите API-ключ в настройках мода");

        std::string prompt =
            "You build Geometry Dash cube layouts. Reply ONLY with JSON: "
            "{\"message\": \"short reply in Russian\", \"objects\": "
            "[{\"t\": \"block|slab|spike|orb|pad\", \"x\": 0, \"y\": 0}]}. "
            "x and y are grid cells, y=0 is on the ground, x starts at 0 and goes right. "
            "The cube moves about 10 cells per second and jumps over at most 3 spikes. "
            "Keep it beatable, at most 200 objects.\nChat so far:\n";
        size_t from = f->chat.size() > 6 ? f->chat.size() - 6 : 0;
        for (size_t i = from; i < f->chat.size(); i++) prompt += f->chat[i] + "\n";
        prompt += "Request: " + text;
        say("Вы: " + text);

        auto parts = matjson::Value::array();
        parts.push(matjson::makeObject({{"text", prompt}}));
        auto contents = matjson::Value::array();
        contents.push(matjson::makeObject({{"parts", parts}}));
        auto body = matjson::makeObject({
            {"contents", contents},
            {"generationConfig", matjson::makeObject({{"responseMimeType", "application/json"}})}
        });

        auto url = "https://generativelanguage.googleapis.com/v1beta/models/" +
            Mod::get()->getSettingValue<std::string>("model") + ":generateContent";
        auto req = web::WebRequest();
        req.header("x-goog-api-key", key);
        req.bodyJSON(body);
        f->busy = true;
        f->task.spawn(req.post(url), [this](web::WebResponse res) {
            this->receive(res);
        });
    }

    void receive(web::WebResponse const& res) {
        m_fields->busy = false;
        if (!res.ok()) return say(fmt::format("Ошибка сервера: {}", res.code()));
        auto json = res.json().unwrapOr(matjson::Value());
        auto text = json["candidates"][0]["content"]["parts"][0]["text"].asString().unwrapOr("");
        auto reply = matjson::parse(text).unwrapOr(matjson::Value());
        if (!reply.contains("objects")) return say("ИИ прислал непонятный ответ");

        // Build to the right of everything already in the level
        float start = 300.f;
        for (auto obj : CCArrayExt<GameObject*>(m_editorLayer->m_objects)) {
            start = std::max(start, obj->getPositionX() + 90.f);
        }
        start = static_cast<int>(start / 30) * 30 + 15.f;

        std::string data;
        int count = 0;
        for (auto& item : reply["objects"]) {
            auto type = item["t"].asString().unwrapOr("");
            int id = type == "block" ? 1 : type == "slab" ? 40 : type == "spike" ? 8
                : type == "orb" ? 36 : type == "pad" ? 35 : 0;
            int x = item["x"].asInt().unwrapOr(-1);
            int y = item["y"].asInt().unwrapOr(-1);
            if (!id || x < 0 || x > 1000 || y < 0 || y > 30 || count >= 200) continue;
            data += fmt::format("1,{},2,{},3,{};", id, start + x * 30, 15 + y * 30);
            count++;
        }
        if (count) {
            auto added = m_editorLayer->createObjectsFromString(data, true, true);
            if (added) m_fields->batches.push_back(added);
        }
        say(fmt::format("ИИ: {} (+{} объектов)",
            reply["message"].asString().unwrapOr("готово"), count));
    }

    void undoAI() {
        if (m_fields->batches.empty()) return say("Добавлений ИИ нет");
        this->deselectAll();
        auto batch = m_fields->batches.back();
        for (auto obj : CCArrayExt<GameObject*>(batch.data())) {
            if (m_editorLayer->m_objects->containsObject(obj)) {
                m_editorLayer->removeObject(obj, true);
            }
        }
        m_fields->batches.pop_back();
        say("Последнее добавление ИИ удалено");
    }
};

class AIChat : public Popup {
    AIEditorUI* m_owner = nullptr;
    CCLabelTTF* m_log = nullptr;
    TextInput* m_input = nullptr;

    void button(char const* text, float x, SEL_MenuHandler handler) {
        auto sprite = ButtonSprite::create(text);
        sprite->setScale(.6f);
        auto item = CCMenuItemSpriteExtra::create(sprite, this, handler);
        item->setPosition({x, 25});
        m_buttonMenu->addChild(item);
    }

    bool init(AIEditorUI* owner) {
        if (!Popup::init(360.f, 250.f)) return false;
        m_owner = owner;
        this->setTitle("AI Builder");
        // TTF font, because the game's fonts have no Cyrillic
        m_log = CCLabelTTF::create("", "Arial", 11, {320, 130},
            kCCTextAlignmentLeft, kCCVerticalTextAlignmentBottom);
        m_log->setPosition({180, 150});
        m_mainLayer->addChild(m_log);
        m_input = TextInput::create(320.f, "cube, easy, 5 seconds");
        m_input->setCommonFilter(CommonFilter::Any);
        m_input->setMaxCharCount(200);
        m_input->setPosition({180, 62});
        m_mainLayer->addChild(m_input);
        this->button("Send", 70, menu_selector(AIChat::onSend));
        this->button("Undo AI", 180, menu_selector(AIChat::onUndoAI));
        this->button("Undo", 290, menu_selector(AIChat::onUndo));
        this->refresh();
        return true;
    }

    void onSend(CCObject*) {
        std::string text = m_input->getString();
        if (text.empty()) return;
        m_input->setString("");
        m_owner->send(text);
    }
    void onUndoAI(CCObject*) { m_owner->undoAI(); }
    void onUndo(CCObject*) { m_owner->undoLastAction(nullptr); }

public:
    static AIChat* create(AIEditorUI* owner) {
        auto ret = new AIChat();
        if (ret->init(owner)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    void refresh() {
        auto& chat = m_owner->m_fields->chat;
        std::string out;
        size_t from = chat.size() > 6 ? chat.size() - 6 : 0;
        for (size_t i = from; i < chat.size(); i++) out += chat[i] + "\n";
        m_log->setString(out.c_str());
    }
};

void AIEditorUI::onAI(CCObject*) {
    auto popup = AIChat::create(this);
    popup->setID("chat"_spr);
    popup->show();
}

void AIEditorUI::say(std::string const& line) {
    m_fields->chat.push_back(line);
    if (auto node = CCScene::get()->getChildByID("chat"_spr)) {
        static_cast<AIChat*>(node)->refresh();
    }
}
