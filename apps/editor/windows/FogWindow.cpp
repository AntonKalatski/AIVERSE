// Fog of war settings of the open game: mode (full / explored / none), optional memory (ghosts of last seen
// objects, orders on them), look presets (classic, memory, clouds, paper, tactical, pixel), colour, transparency,
// style (smooth, cells, grid, dithered pattern), cover pattern, rim, remembered ground and ghost looks, soft edges,
// reveal fade, cloudy noise, cell grid (docs/fog-of-war.md).
// Stored in rules.json "fogOfWar" through rules_merge (validated, undoable like any rules edit);
// the play-test in the Game window shows the result immediately.
#include <algorithm>
#include <cmath>
#include "../Editor.h"
#include "../EditorUtil.h"
#include "../../../engine/view/FogStyle.h"

namespace aiverse::editor {

class FogWindow : public EditorWindow {
public:
    const char* id() const override { return "fog"; }
    const char* title() const override { return "Туман войны"; }
    const char* group() const override { return "world"; }
    const char* dockArea() const override { return "right-bottom"; }
    int order() const override { return 6; }
    bool openByDefault() const override { return false; }

    void draw(Editor& ed) override {
        auto& ws = ed.ws();
        if (ws.project.dir.empty()) { ui::emptyStateHere(ICON_FOG, "Игра не открыта", "Файл → Открыть проект"); return; }
        const Json& f = ws.project.rulesJson["fogOfWar"];
        ui::section(ICON_EYE, "Режим (влияет на игру)");
        static const char* modes[] = {"full", "explored", "none"};
        static const char* modeNames[] = {"Полный", "Разведано", "Без тумана"};
        static const char* modeHelp[] = {"Чёрная карта, разведанное темнее", "Карта открыта, враги — только в зоне видимости", "Все видят всё"};
        std::string mode = f.getStr("mode", "full");
        int mi = mode == "explored" ? 1 : mode == "none" || mode == "off" ? 2 : 0;
        if (ui::segmented("##mode", mi, modeNames, 3)) set(ed, "mode", Json::string(modes[mi]));
        ui::hint(modeHelp[mi]);
        bool share = f.getBool("shareAllies", true);
        if (ui::checkbox("Союзники видят общее", &share)) set(ed, "shareAllies", Json::fromBool(share));
        bool los = f.getBool("lineOfSight", false);
        if (ui::checkbox("3D: линия видимости по высотам", &los)) set(ed, "lineOfSight", Json::fromBool(los));
        ui::help("Видимость считается лучом от глаз юнита: холмы, уровни скал, стены (тип \"vision\": {\"blocks\": h}), "
                 "дым (delivery.blocksVision) и нераскопанная порода закрывают то, что за ними. Вышки видят дальше "
                 "(\"vision\": {\"eye\": h}), летающие и \"seesOver\" — поверх всего.");
        if (los && ui::beginProps("##los")) {
            float rock = float(f["rockHeight"].toDouble(2));
            ui::prop("Высота породы");
            ImGui::SliderFloat("##rock", &rock, 0, 6, "%.1f");
            if (ImGui::IsItemDeactivatedAfterEdit()) set(ed, "rockHeight", Json::number(double(rock), 1));
            ui::endProps();
        }

        ui::section(ICON_EYE, "Память");
        {   // optional (off by default): fogOfWar.memory
            static const char* mems[] = {"none", "structures", "all"};
            static const char* memNames[] = {"Нет", "Здания", "Здания и юниты"};
            const Json& mj = f["memory"];
            std::string mem = mj.isString() ? mj.str() : mj.boolean(false) ? "structures" : "none";
            int mm = mem == "structures" ? 1 : mem == "all" || mem == "units" ? 2 : 0;
            if (ui::segmented("##memory", mm, memNames, 3)) set(ed, "memory", Json::string(mems[mm]));
            ui::hint(mm == 0 ? "Разведанное место показывает только рельеф"
                             : "Игрок видит последнее, что видел, и может приказать атаковать призрак: юниты идут туда, где его видели");
        }

        ui::section(ICON_LAYERS, "3D-туман");
        {   // optional (off by default): fogOfWar.volume, PRISMA local fog over the same field
            const Json& vj = f["volume"];
            bool on = vj.isObject() ? vj.getBool("enabled", true) : vj.boolean(false);
            if (ui::beginProps("##fogvol")) {
            ui::prop("Объёмный слой", "Облака или дым над картой: плотные над неразведанным, тонкие над памятью, в зоне видимости их нет");
            if (ImGui::Checkbox("##volon", &on)) setNested(ed, f, "volume", "enabled", Json::fromBool(on));
            if (on) {
                static const char* styles[] = {"clouds", "shroud"};
                static const char* styleNames[] = {"Облачный вал", "Тёмная пелена"};
                int st = vj.isObject() && vj.getStr("style", "clouds") == "shroud" ? 1 : 0;
                ui::prop("Вид", "Облачный вал: светлые облака стеной на краю видимости. Тёмная пелена: низкий тёмный слой, память затемнена, неизвестное чёрное, дымка по краю видимости");
                if (ui::segmented("##volstyle", st, styleNames, 2)) setNested(ed, f, "volume", "style", Json::string(styles[st]));
                if (st == 1) nested(ed, f, "volume", "edge", "Дымка по краю", 0.5f, 0, 3, "Клубы дыма на границе видимости");
                nested(ed, f, "volume", "height", "Высота слоя", 6, 0.5f, 30, "Верх облаков над землёй, в клетках");
                nested(ed, f, "volume", "density", "Плотность", 2.5f, 0, 8);
                nested(ed, f, "volume", "explored", "Над памятью", 0.12f, 0, 1, "Высота и плотность слоя над разведанной землёй вне видимости; 0 = чисто");
                nested(ed, f, "volume", "scale", "Размер клубов", 5, 0.5f, 40);
                nested(ed, f, "volume", "coverage", "Сплошность", 0.7f, 0, 1);
                nested(ed, f, "volume", "softness", "Мягкость", 0.3f, 0.01f, 1);
                nested(ed, f, "volume", "selfShadow", "Тени в облаках", 1, 0, 1);
                float vc[3] = {0.8f, 0.82f, 0.86f};
                if (vj.isObject()) readColor(vj["color"], vc);
                ui::prop("Цвет");
                if (colorField("##volc", vc, 6)) setNested(ed, f, "volume", "color", rgb(vc));
            }
            ui::endProps();
            }
            ui::hint(on ? "Рисуется в HDR-кадре (PRISMA); на слабых видеокартах остаётся плоский туман"
                        : "Выключено: только плоский туман");
        }

        ui::section(ICON_PALETTE, "Пресет");
        {
            const std::string cur = f.getStr("preset", "classic");
            int i = 0;
            for (const auto& p : view::kFogPresets) {
                const bool on = cur == p.id;
                if (i % 3) ImGui::SameLine();
                if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                if (ImGui::Button(presetName(p.id), ImVec2(ImGui::GetContentRegionAvail().x / float(3 - i % 3) - 4, 0))) {
                    Json q = Json::object();
                    q.set("preset", Json::string(p.id));
                    Json r = ed.ws().call("fog_preset", q);
                    message_ = r.has("error") ? r.getStr("error") : "";
                    if (!r.has("error")) ed.reloadRules();
                }
                if (on) ImGui::PopStyleColor();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", p.description);
                ++i;
            }
            ui::hint("Пресет задаёт весь вид; любые настройки ниже меняют его поверх.");
        }

        ui::section(ICON_PALETTE, "Вид");
        bool show = f.getBool("show", true);
        if (ui::checkbox("Рисовать туман", &show)) set(ed, "show", Json::fromBool(show));
        ui::help("Выключено: туман не рисуется, но враги вне видимости всё равно скрыты (режим выше).");
        if (ui::beginProps("##look")) {
            float col[3] = {8 / 255.0f, 10 / 255.0f, 14 / 255.0f};
            readColor(f["color"], col);
            ui::prop("Цвет");
            if (colorField("##col", col, 0)) set(ed, "color", rgb(col));
            slider(ed, f, "unexplored", "Неразведанное", 0.92f, 0, 1);
            slider(ed, f, "explored", "Разведанное", 0.47f, 0, 1);
            static const char* styles[] = {"smooth", "cells", "grid", "pattern"};
            static const char* styleNames[] = {"Мягкие края", "Клетки", "Клетки с сеткой", "Узор (классика)"};
            std::string st = f.getStr("style", "smooth");
            int si = st == "cells" ? 1 : st == "grid" ? 2 : st == "pattern" ? 3 : 0;
            ui::prop("Стиль");
            if (ImGui::Combo("##style", &si, styleNames, 4)) set(ed, "style", Json::string(styles[si]));
            int soft = int(f["softness"].integer(2));
            ui::prop("Мягкость", "Ширина размытого края, клеток");
            ImGui::SliderInt("##soft", &soft, 0, 6, "%d клет.");
            if (ImGui::IsItemDeactivatedAfterEdit()) set(ed, "softness", Json::number(int64_t(soft)));
            slider(ed, f, "fade", "Проявление, с", 0.3f, 0, 3);
            slider(ed, f, "noise", "Облачные края", 0.0f, 0, 1);
            slider(ed, f, "height", "Высота слоя", 1.3f, 0, 4, "Насколько высоко над землёй лежит туман: закрывает юнитов и низкие здания в неразведанных клетках.");
            static const char* pats[] = {"flat", "clouds", "paper", "tactical", "pixel"};
            static const char* patNames[] = {"Сплошной", "Облака", "Бумага", "Тактическая сетка", "Пиксели"};
            std::string pt = f.getStr("pattern", presetPattern(f.getStr("preset", "classic")));
            int pi = 0;
            for (int k = 0; k < 5; ++k) if (pt == pats[k]) pi = k;
            ui::prop("Покров", "Чем закрыто неразведанное");
            if (ImGui::Combo("##pattern", &pi, patNames, 5)) set(ed, "pattern", Json::string(pats[pi]));
            slider(ed, f, "patternScale", "Масштаб узора", 1.0f, 0.2f, 8);
            float c2[3] = {0.55f, 0.58f, 0.66f};
            readColor(f["color2"], c2);
            ui::prop("Второй цвет", "Тени облаков, штриховка бумаги, линии сетки");
            if (colorField("##col2", c2, 2)) set(ed, "color2", rgb(c2));
            float ec[3] = {8 / 255.0f, 10 / 255.0f, 14 / 255.0f};
            readColor(f["exploredColor"].size() >= 3 ? f["exploredColor"] : f["color"], ec);
            ui::prop("Цвет разведанного");
            if (colorField("##ecol", ec, 3)) set(ed, "exploredColor", rgb(ec));
            ui::endProps();
        }

        ui::section(ICON_PALETTE, "Кромка и память на земле");
        if (ui::beginProps("##edge")) {
            const Json& e = f["edge"];
            nested(ed, f, "edge", "strength", "Кромка", e.isNumber() ? float(e.toDouble()) : 0.0f, 0, 1, "Линия на границе видимости: чернила, свечение");
            nested(ed, f, "edge", "width", "Ширина кромки", 0.08f, 0.01f, 0.5f);
            float rc[3] = {1, 1, 1};
            readColor(e["color"], rc);
            ui::prop("Цвет кромки");
            if (colorField("##rcol", rc, 4)) setNested(ed, f, "edge", "color", rgb(rc));
            nested(ed, f, "memoryGrade", "desaturate", "Обесцветить", 0, 0, 1, "Разведанная земля вне видимости: серая, как воспоминание");
            nested(ed, f, "memoryGrade", "darken", "Затемнить", 0, 0, 1);
            nested(ed, f, "memoryGrade", "scanlines", "Строки развёртки", 0, 0, 1);
            float gt[3] = {1, 1, 1};
            readColor(f["memoryGrade"]["tint"], gt);
            ui::prop("Оттенок памяти");
            if (colorField("##gt", gt, 5)) setNested(ed, f, "memoryGrade", "tint", rgb(gt));
            nested(ed, f, "memoryLook", "opacity", "Призраки: непрозрачность", 0.85f, 0, 1, "Запомненные здания и юниты");
            nested(ed, f, "memoryLook", "desaturate", "Призраки: обесцветить", 0.6f, 0, 1);
            ui::endProps();
        }

        ui::section(ICON_GRID, "Сетка клеток");
        const Json& g = f["grid"];
        static const char* gshow[] = {"none", "fog", "all"};
        static const char* gnames[] = {"Нет", "В тумане", "Везде"};
        std::string gs = g.isObject() ? g.getStr("show", "fog") : "none";
        if (g.isObject() && g["alpha"].toDouble(0.12) <= 0) gs = "none";
        int gi = gs == "fog" ? 1 : gs == "all" || gs == "always" ? 2 : 0;
        if (ui::segmented("##grid", gi, gnames, 3)) {
            Json o = g.isObject() ? g : Json::object();
            o.set("show", Json::string(gshow[gi]));
            if (!o.has("alpha")) o.set("alpha", Json::number(0.15, 2));
            set(ed, "grid", o);
        }
        if (gi > 0 && ui::beginProps("##gridp")) {
            float ga = float(g["alpha"].toDouble(0.15));
            ui::prop("Яркость линий");
            ImGui::SliderFloat("##ga", &ga, 0, 1, "%.2f");
            if (ImGui::IsItemDeactivatedAfterEdit()) { Json o = g; o.set("alpha", Json::number(double(ga), 2)); set(ed, "grid", o); }
            float gc[3] = {1, 1, 1};
            readColor(g["color"], gc);
            ui::prop("Цвет линий");
            if (colorField("##gc", gc, 1)) { Json o = g; o.set("color", rgb(gc)); set(ed, "grid", o); }
            ui::endProps();
        }
        ImGui::Spacing();
        const int n = ed.playing() ? 1 : 2;
        if (ui::wideButton(ICON_UNDO, "Сбросить к стандарту", 0, n)) {
            Json p = Json::object();
            p.set("path", Json::string("fogOfWar"));
            ed.ws().call("rules_delete", p);
            ed.reloadRules();
        }
        if (!ed.playing() && ui::wideButton(ICON_PLAY, "Посмотреть в игре", 1, n, true)) { ed.startPlay(1); ed.focusWindow("game"); }
        if (!message_.empty()) ui::callout(ui::Tone::Error, message_);
        ui::hint("rules.json → fogOfWar (docs/game-format.md)");
    }

private:
    static void readColor(const Json& c, float (&out)[3]) {
        if (c.size() < 3) return;
        for (int i = 0; i < 3; ++i) { double v = c[size_t(i)].toDouble(); out[i] = float(v > 1 ? v / 255 : v); }
    }
    static Json rgb(const float* c) {
        Json a = Json::array();
        for (int i = 0; i < 3; ++i) a.push(Json::number(int64_t(std::lround(std::clamp(c[i], 0.0f, 1.0f) * 255))));
        return a;
    }
    // A row of the props grid.
    void slider(Editor& ed, const Json& f, const char* key, const char* label, float def, float lo, float hi, const char* tip = nullptr) {
        float v = float(f[key].toDouble(def));
        ui::prop(label, tip);
        ImGui::SliderFloat((std::string("##") + key).c_str(), &v, lo, hi, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit()) set(ed, key, Json::number(double(v), 2));
    }
    static const char* presetName(const char* id) {
        const std::string s = id;
        return s == "memory" ? "Серая память" : s == "clouds" ? "Облака" : s == "paper" ? "Бумажная карта"
             : s == "tactical" ? "Тактический" : s == "pixel" ? "Пиксели" : "Классика";
    }
    static const char* presetPattern(const std::string& preset) {
        return preset == "clouds" ? "clouds" : preset == "paper" ? "paper" : preset == "tactical" ? "tactical" : preset == "pixel" ? "pixel" : "flat";
    }
    // A slider over a key of a nested object ("edge", "memoryGrade", "memoryLook").
    void nested(Editor& ed, const Json& f, const char* obj, const char* key, const char* label, float def, float lo, float hi, const char* tip = nullptr) {
        const Json& o = f[obj];
        float v = o.isObject() ? float(o[key].toDouble(def)) : def;
        ui::prop(label, tip);
        ImGui::SliderFloat((std::string("##") + obj + key).c_str(), &v, lo, hi, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit()) setNested(ed, f, obj, key, Json::number(double(v), 2));
    }
    void setNested(Editor& ed, const Json& f, const char* obj, const char* key, const Json& value) {
        Json o = f[obj].isObject() ? f[obj] : Json::object();
        o.set(key, value);
        set(ed, obj, o);
    }
    void set(Editor& ed, const char* key, const Json& value) {
        Json v = Json::object();
        v.set(key, value);
        Json p = Json::object();
        p.set("path", Json::string("fogOfWar"));
        p.set("value", v);
        Json r = ed.ws().call("rules_merge", p);
        message_ = r.has("error") ? r.getStr("error") : "";
        if (!r.has("error")) ed.reloadRules();
    }
    // Colour button whose picker edits a local copy; the rules are written once, when the picker closes
    // (writing on every drag step would reload the rules each frame).
    bool colorField(const char* label, float (&c)[3], int slot) {
        float* tmp = tmp_[slot];
        if (!editing_[slot]) { tmp[0] = c[0]; tmp[1] = c[1]; tmp[2] = c[2]; }
        if (ImGui::ColorEdit3(label, tmp, ImGuiColorEditFlags_NoInputs)) editing_[slot] = true;
        if (editing_[slot] && !ImGui::IsItemActive() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            editing_[slot] = false;
            c[0] = tmp[0]; c[1] = tmp[1]; c[2] = tmp[2];
            return true;
        }
        return false;
    }
    std::string message_;
    bool editing_[7] = {};
    float tmp_[7][3] = {};
};

AIVERSE_EDITOR_WINDOW(FogWindow);

} // namespace aiverse::editor
