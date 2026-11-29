#include "lotd_inventory.hpp"
#include "lotd_canvas.hpp"
#include "lotd_reflection.hpp"
#include "lotd_rig_math.hpp"
#include "lotd_wheel.hpp"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {
using namespace lotd_rig_math;
struct Item {
    void *actor = nullptr;
    std::wstring title;
};
std::vector<Item> items;
FFVRNativeCamera::Logger logger = nullptr;
void *owner = nullptr;
void *queued = nullptr;
DWORD queueStarted = 0, lastAttempt = 0;
bool opened = false;
int selected = -1;
unsigned page = 0;
Vec anchor{};
Basis axes{};
thread_local void *lastCanvas = nullptr;
thread_local DWORD canvasTick = 0;
thread_local bool drawing = false;
std::uint64_t drawnSerial = 0;
bool reportedDraw = false;
bool toggleMode = false;
std::vector<Item> Inventory(void *pawn) {
    std::vector<Item> result;
    std::vector<void *> visited;
    for (void *item = lotd_reflection::Object(pawn, L"Inventory"); item && visited.size() < 128;
         item = lotd_reflection::Object(item, L"Inventory")) {
        if (std::find(visited.begin(), visited.end(), item) != visited.end())
            break;
        visited.push_back(item);
        bool deleted = false;
        if (lotd_reflection::Boolean(item, L"bDeleteMe", deleted) && deleted)
            continue;
        if (!lotd_reflection::Function(item, L"PutDown"))
            continue;
        auto title = lotd_reflection::String(item, L"OfficialName");
        if (title.empty())
            title = lotd_reflection::String(item, L"ItemName");
        if (title.empty())
            title = L"Weapon " + std::to_wstring(result.size() + 1);
        if (title.size() > 28)
            title = title.substr(0, 27) + L"…";
        result.push_back({item, title});
        if (result.size() == lotd::wheel::capacity)
            break;
    }
    return result;
}
bool Contains(const std::vector<Item> &list, void *actor) {
    return std::any_of(list.begin(), list.end(), [&](const Item &i) { return i.actor == actor; });
}
float Number(void *object, const wchar_t *name, float fallback = 0) {
    if (auto value = lotd_reflection::Float(object, name))
        return *value;
    if (auto value = lotd_reflection::Integer(object, name))
        return float(*value);
    return fallback;
}
void Icon(void *canvas, void *weapon, Vec center, Basis basis, float width, float height, bool selected) {
    struct Plane {
        float x, y, z, w;
    };
    using Tile = void(__thiscall *)(void *, void *, float, float, float, float, float, float, float, float,
                                    float, Plane, Plane);
    static auto tile = reinterpret_cast<Tile>(GetProcAddress(
        GetModuleHandleW(L"Engine.dll"), "?DrawTile@UCanvas@@QAEXPAVUMaterial@@MMMMMMMMMVFPlane@@1@Z"));
    void *material = lotd_reflection::Object(weapon, L"icon");
    float sw = Number(weapon, L"iconWidth"), sh = Number(weapon, L"iconHeight");
    if (!tile || !material || sw <= 0 || sh <= 0)
        return;
    const float ratio = sw / sh, wide = std::min(.14f, .10f * ratio) * FFVRNativeCamera::UnitsPerMeter(),
                high = wide / ratio;
    Vec corner = Add(center, Add(Scale(basis.y, -wide * .5f), Scale(basis.z, high * .5f)));
    float x = 0, y = 0, right = 0, bottom = 0;
    if (!FFVRNativeCamera::ProjectWorldPoint(corner, width, height, x, y) ||
        !FFVRNativeCamera::ProjectWorldPoint(Add(corner, Add(Scale(basis.y, wide), Scale(basis.z, -high))),
                                             width, height, right, bottom))
        return;
    tile(canvas, material, x, y, right - x, bottom - y, Number(weapon, L"iconOffsetU"),
         Number(weapon, L"iconOffsetV"), sw, sh, 1, selected ? Plane{.45f, 1, .55f, 1} : Plane{1, 1, 1, 1},
         {0, 0, 0, 0});
}
void SwitchTick(void *pawn) {
    if (!queued)
        return;
    const DWORD now = GetTickCount();
    if (DWORD(now - queueStarted) > 2500 || !Contains(Inventory(pawn), queued)) {
        queued = nullptr;
        return;
    }
    void *current = lotd_reflection::Object(pawn, L"Weapon");
    if (current == queued) {
        if (logger)
            logger("weapon_selection", "native weapon switch completed", 0);
        queued = nullptr;
        return;
    }
    if (DWORD(now - lastAttempt) < 150)
        return;
    lastAttempt = now;
    // Follow AdvancedPlayerController.SwitchWeapon exactly, including PutDown's
    // veto.
    void *pending = lotd_reflection::Object(pawn, L"PendingWeapon");
    if (pending)
        return;
    if (!lotd_reflection::SetObject(pawn, L"PendingWeapon", queued)) {
        queued = nullptr;
        return;
    }
    int accepted = 1;
    if (current) {
        accepted = 0;
        lotd_reflection::Invoke(current, L"PutDown", &accepted);
    } else {
        unsigned char empty[16]{};
        lotd_reflection::Invoke(pawn, L"ChangedWeapon", empty);
    }
    if (!accepted && lotd_reflection::Object(pawn, L"PendingWeapon") == queued)
        lotd_reflection::SetObject(pawn, L"PendingWeapon", nullptr);
}
struct CanvasState {
    void *canvas;
    float *x, *y, *sx, *sy;
    float oldX, oldY, oldSX, oldSY;
    void *color;
    unsigned oldColor;
    unsigned char *style;
    unsigned char oldStyle;
    explicit CanvasState(void *c)
        : canvas(c), x(lotd_reflection::Float(c, L"CurX")), y(lotd_reflection::Float(c, L"CurY")),
          sx(lotd_reflection::Float(c, L"FontScaleX")), sy(lotd_reflection::Float(c, L"FontScaleY")),
          oldX(x ? *x : 0), oldY(y ? *y : 0), oldSX(sx ? *sx : 1), oldSY(sy ? *sy : 1),
          color(lotd_reflection::Address(
              c,
              lotd_reflection::Property(c, L"DrawColor", "?StaticClass@UStructProperty@@SAPAVUClass@@XZ"))),
          oldColor(color ? *static_cast<unsigned *>(color) : 0),
          style(static_cast<unsigned char *>(lotd_reflection::Address(
              c, lotd_reflection::Property(c, L"Style", "?StaticClass@UByteProperty@@SAPAVUClass@@XZ")))),
          oldStyle(style ? *style : 0) {}
    ~CanvasState() {
        if (x)
            *x = oldX;
        if (y)
            *y = oldY;
        if (sx)
            *sx = oldSX;
        if (sy)
            *sy = oldSY;
        if (color)
            *static_cast<unsigned *>(color) = oldColor;
        if (style)
            *style = oldStyle;
    }
    void Text(const std::wstring &value, float px, float py, float scale, unsigned tint) {
        if (!x || !y || !color)
            return;
        using Print = void(__cdecl *)(void *, void *, float, float, int, const wchar_t *, ...);
        using Measure = void(__cdecl *)(void *, void *, float, float, int &, int &, const wchar_t *, ...);
        static auto print = reinterpret_cast<Print>(GetProcAddress(
            GetModuleHandleW(L"Engine.dll"), "?WrappedPrintf@UCanvas@@UAAXPAVUFont@@MMHPBGZZ"));
        static auto measure = reinterpret_cast<Measure>(GetProcAddress(
            GetModuleHandleW(L"Engine.dll"), "?WrappedStrLenf@UCanvas@@UAAXPAVUFont@@MMAAH1PBGZZ"));
        void *font = lotd_reflection::Object(canvas, L"Font");
        if (!print || !measure || !font)
            return;
        int width = 0, height = 0;
        measure(canvas, font, scale, scale, width, height, L"%s", value.c_str());
        if (style)
            *style = 1;
        *x = px - width * .5f + 1;
        *y = py + 1;
        *static_cast<unsigned *>(color) = 0xff000000;
        print(canvas, font, scale, scale, 0, L"%s", value.c_str());
        *x = px - width * .5f;
        *y = py;
        *static_cast<unsigned *>(color) = tint;
        print(canvas, font, scale, scale, 0, L"%s", value.c_str());
    }
    float FontHeight() {
        using Measure = void(__cdecl *)(void *, void *, float, float, int &, int &, const wchar_t *, ...);
        auto measure = reinterpret_cast<Measure>(GetProcAddress(
            GetModuleHandleW(L"Engine.dll"), "?WrappedStrLenf@UCanvas@@UAAXPAVUFont@@MMAAH1PBGZZ"));
        int width = 0, height = 0;
        void *font = lotd_reflection::Object(canvas, L"Font");
        if (measure && font)
            measure(canvas, font, 1.f, 1.f, width, height, L"%s", L"M");
        return float(std::max(1, height));
    }
};
} // namespace
namespace lotd_inventory {
void Initialize(FFVRNativeCamera::Logger log) { logger = log; }
void Tick(std::uint32_t command) {
    void *pawn = lotd_reflection::Object(FFVRNativeCamera::LocalController(), L"Pawn");
    auto health = lotd_reflection::Integer(pawn, L"Health");
    if (health && *health <= 0) {
        opened = false;
        queued = nullptr;
        return;
    }
    if (!lotd::wheel::Valid(command) || !pawn) {
        opened = false;
        queued = nullptr;
        items.clear();
        return;
    }
    if (owner != pawn) {
        opened = false;
        queued = nullptr;
        items.clear();
        owner = pawn;
    }
    const bool open = lotd::wheel::Open(command);
    toggleMode = lotd::wheel::Toggle(command);
    if (open && !opened) {
        reportedDraw = false;
        items = Inventory(pawn);
        Vec head{};
        lotd_camera::Rot view{};
        if (!FFVRNativeCamera::GetHeadPose(head, view))
            return;
        axes = FromRot(view);
        anchor = Add(head, Apply(axes, {.95f * FFVRNativeCamera::UnitsPerMeter(), 0,
                                        -.04f * FFVRNativeCamera::UnitsPerMeter()}));
        if (logger) {
            char text[96]{};
            std::snprintf(text, sizeof(text), "radial inventory opened: %u owned weapons",
                          unsigned(items.size()));
            logger("weapon_selection", text, 0);
        }
    }
    const unsigned pages = std::max(1u, unsigned(items.size() + 7) / 8);
    page = lotd::wheel::Page(command) % pages;
    selected = lotd::wheel::Selected(command);
    if (!open && opened && selected >= 0) {
        unsigned index = page * 8 + unsigned(selected);
        if (index < items.size() && Contains(Inventory(pawn), items[index].actor)) {
            queued = items[index].actor;
            queueStarted = GetTickCount();
            lastAttempt = 0;
            if (logger)
                logger("weapon_selection", "radial choice queued through native PendingWeapon/PutDown", 0);
        }
    }
    opened = open;
    SwitchTick(pawn);
}
void ObserveCanvas(void *canvas) {
    lastCanvas = canvas;
    canvasTick = GetTickCount();
}
void Draw() {
    if (!opened || drawing || !lastCanvas || DWORD(GetTickCount() - canvasTick) > 100)
        return;
    auto serial = FFVRNativeCamera::FrameSerial();
    if (!serial || serial == drawnSerial)
        return;
    drawnSerial = serial;
    float fullWidth = 0, fullHeight = 0;
    auto width = &fullWidth, height = &fullHeight;
    if (!lotd::canvas::Size(lastCanvas, fullWidth, fullHeight))
        return;
    lotd::canvas::Region fullViewport(lastCanvas);
    struct DrawGuard {
        DrawGuard() { drawing = true; }
        ~DrawGuard() { drawing = false; }
    } guard;
    struct FontGuard {
        void *canvas, *original;
        ~FontGuard() { lotd_reflection::SetObject(canvas, L"Font", original); }
    } fontGuard{lastCanvas, lotd_reflection::Object(lastCanvas, L"Font")};
    void *font = nullptr;
    lotd_reflection::Invoke(lotd_reflection::Object(FFVRNativeCamera::LocalController(), L"myHUD"),
                            L"GetSmallFontRef", &font);
    if (font)
        lotd_reflection::SetObject(lastCanvas, L"Font", font);
    if (!reportedDraw && logger) {
        reportedDraw = true;
        char text[160]{};
        std::snprintf(text, sizeof(text), "radial HUD drawn: viewport=%.0fx%.0f items=%u font=%p",
                      double(*width), double(*height), unsigned(items.size()), font);
        logger("weapon_selection", text, 0);
    }
    CanvasState state(lastCanvas);
    const float units = FFVRNativeCamera::UnitsPerMeter(), fontHeight = state.FontHeight();
    auto label = [&](const std::wstring &text, float y, float z, unsigned color) {
        float x = 0, yy = 0, topX = 0, topY = 0;
        Vec point = Add(anchor, Apply(axes, {0, y * units, z * units}));
        if (!FFVRNativeCamera::ProjectWorldPoint(point, *width, *height, x, yy))
            return;
        float scale = 1;
        if (FFVRNativeCamera::ProjectWorldPoint(Add(point, Scale(axes.z, .045f * units)), *width, *height,
                                                topX, topY))
            scale = std::clamp(std::fabs(topY - yy) / fontHeight, .6f, 6.f);
        state.Text(text, x, yy, scale, color);
    };
    label(L"WEAPONS  " + std::to_wstring(page + 1) + L"/" +
              std::to_wstring(std::max(1u, unsigned(items.size() + 7) / 8)),
          0, .49f, 0xffffdf80);
    label(toggleMode ? L"Right trigger: equip   B: cancel" : L"Release grip: equip   B: cancel", 0, -.46f,
          0xffffffff);
    label(toggleMode ? L"Grip: close   A: next page" : L"Left stick: move   A: next page", 0, -.53f,
          0xffcccccc);
    if (items.empty()) {
        label(L"No weapons", 0, 0, 0xffffffff);
        return;
    }
    void *current = lotd_reflection::Object(owner, L"Weapon");
    for (unsigned n = 0; n < 8; ++n) {
        unsigned i = page * 8 + n;
        if (i >= items.size())
            break;
        const float angle = float(n) * lotd_camera::pi * .25f;
        bool chosen = selected == int(n);
        auto shortTitle = items[i].title;
        if (shortTitle.size() > 18)
            shortTitle = shortTitle.substr(0, 17) + L"…";
        std::wstring title = (chosen ? L"> " : items[i].actor == current ? L"* " : L"") + shortTitle;
        const float y = std::sin(angle) * .36f, z = std::cos(angle) * .36f;
        Icon(lastCanvas, items[i].actor, Add(anchor, Apply(axes, {0, y * units, (z + .045f) * units})), axes,
             *width, *height, chosen);
        label(title, y, z - .025f, chosen ? 0xff70ff90 : 0xffffffff);
    }
}
void Stop() {
    items.clear();
    queued = owner = nullptr;
    opened = false;
    lastCanvas = nullptr;
    logger = nullptr;
}
bool Drawing() { return drawing; }
bool Active() { return opened; }
} // namespace lotd_inventory
