#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <utility>

#include "common/example_app.h"
#include "l3_settings_assets.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/layer_stack.h"
#include "mooncake_ui/core/transition.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/kit/state_store.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "settings_style.h"

namespace mcui::examples {
namespace l3_settings {
namespace {

using core::Binding;
using core::GestureEvent;
using core::GestureType;
using core::HashId;
using core::InputEvent;
using core::InputEventType;
using core::WidgetId;
using kit::PageBuilder;
using kit::TextRole;
using render::Canvas;
using render::Rect;

enum class Page { kHome, kDisplay, kSound, kSystem, kAbout };
enum class ScenePass { kLive, kOutgoingSnapshot, kPageEntry };
enum class Action { kNone, kBack, kDisplay, kSound, kSystem, kAbout, kReset, kCancel,
                    kConfirm };

constexpr const char* kPageTitles[]{"Settings", "Display", "Sound", "System", "About"};
constexpr uint8_t kModalLayer = 1;
constexpr int16_t kArcMargin = 10;
constexpr int16_t kGroupPadding = 4;
constexpr int16_t kGroupGap = 8;
constexpr kit::DividerProps kRowDivider{.inset_left = kRowInset, .inset_right = kRowInset};
constexpr int16_t kListEndGap = 12;
constexpr int16_t kAppearanceBottomGap = 6;
constexpr uint8_t kBackChevronPixels[]{0x06, 0x0c, 0x18, 0x30, 0x60,
                                      0x60, 0x30, 0x18, 0x0c, 0x06};
constexpr render::AlphaMaskAsset kBackChevron{
    .data = kBackChevronPixels, .width = 8, .height = 10, .stride_bytes = 1, .bpp = 1};
constexpr auto kScrollId = HashId("settings.scroll");
constexpr auto kBrightnessId = HashId("settings.brightness");
constexpr auto kVolumeId = HashId("settings.volume");
constexpr auto kModalId = HashId("settings.reset.dialog");
constexpr auto kTransitionId = HashId("settings.transition");
constexpr core::ScrollConfig kScrollConfig{
    .max_overscroll = 56.0f, .bounce_spring = {.stiffness = 210.0f, .damping = 23.0f}};
constexpr core::SpringConfig kTransitionSpring{.stiffness = 420.0f, .damping = 42.0f};
constexpr float kScrollbarFadeInMs = 120.0f;
constexpr float kScrollbarFadeOutMs = 240.0f;
constexpr std::array kSleepOptions{"30 s", "1 min", "5 min"};
constexpr std::array kThemeOptions{"Dark", "Light"};
constexpr std::array kNetworkOptions{"Auto", "Manual"};

struct Settings {
  float brightness = 70;
  float volume = 50;
  int theme = 1;
  int auto_sleep = 1;
  int network = 0;
  bool touch_sounds = true;
  bool haptics = true;
  bool mute = false;
  bool bluetooth = true;

  bool operator==(const Settings&) const = default;
};

struct SnapshotKey {
  Page page;
  Settings settings;
  float scroll_offset;

  bool operator==(const SnapshotKey&) const = default;
};

struct PageSnapshot {
  render::OwnedSurface surface;
  std::optional<SnapshotKey> key;
};

struct DetailMetrics {
  int16_t level;
  int16_t choice;
  int16_t toggle;
  int16_t value;
};

constexpr DetailMetrics kCompactDetail{64, 66, 44, 40};
constexpr DetailMetrics kTallDetail{84, 82, 56, 52};

int16_t Coordinate(int value) { return static_cast<int16_t>(value); }

const char* PageTitle(Page page) { return kPageTitles[static_cast<std::size_t>(page)]; }

WidgetId ScrollId(Page page) { return core::CombineId(HashId(PageTitle(page)), kScrollId); }

int ArcRadius(Rect viewport) {
  return std::min(viewport.width, viewport.height) / 2 - kArcMargin;
}

kit::Theme SettingsTheme(bool light) {
  auto theme = light ? kit::DefaultLightTheme() : kit::DefaultDarkTheme();
  theme.title_font = assets::TitleFont();
  theme.body_font = assets::BodyFont();
  theme.caption_font = assets::CaptionFont();
  theme.title_scale = theme.title_font == nullptr ? 2 : 1;
  theme.radius = 12;
  theme.animate_widgets = true;
  return theme;
}

template <typename Body>
void SettingsGroup(PageBuilder& builder, const char* title, int16_t width, int height,
                   Body&& body) {
  constexpr int16_t kHeadingHeight = 14;
  constexpr int16_t kHeadingGap = 4;
  const auto panel_height = Coordinate(height + 2 * kGroupPadding);
  const auto total_height =
      Coordinate(panel_height + (title == nullptr ? 0 : kHeadingHeight + kHeadingGap));
  builder.VStack({.gap = kHeadingGap, .width = width, .height = total_height}, [&] {
    if (title != nullptr) {
      builder.HStack({.gap = 0, .height = kHeadingHeight}, [&] {
        builder.Spacer(kGroupPadding + kRowInset);
        builder.Label({.text = title, .role = TextRole::kCaption, .height = kHeadingHeight,
                       .ellipsis = true});
      });
    }
    builder.Card({.gap = 0, .padding = kGroupPadding, .height = panel_height}, body);
  });
}

template <std::size_t N>
void ChoiceRow(PageBuilder& builder, const char* label, const std::array<const char*, N>& options,
               int& selected, int16_t height) {
  const bool tall = height > kCompactDetail.choice;
  constexpr int16_t kChoiceInset = 4;
  constexpr int16_t kLabelGap = 8;
  const int16_t label_height = tall ? 22 : 16;
  builder.VStack({.gap = kLabelGap, .padding = kChoiceInset, .height = height}, [&] {
    builder.HStack({.gap = 0, .height = label_height}, [&] {
      builder.Spacer(kChoiceInset);
      builder.Label({.text = label, .role = tall ? TextRole::kTitle : TextRole::kBody,
                     .height = label_height, .ellipsis = true});
    });
    builder.SegmentedControl({.options = options.data(), .option_count = options.size(),
                              .selected = Binding<int>::FromPointer(&selected),
                              .height = Coordinate(height - 2 * kChoiceInset - kLabelGap -
                                                   label_height)});
  });
}

class SettingsApp final : public IExampleApp {
 public:
  const char* Name() const override { return "l3_settings"; }

  bool Init(const ExampleHostContext& host) override {
    Shutdown();
    viewport_ = {0, 0, host.caps.width, host.caps.height};
    mask_ = host.caps.mask;
    gesture_ = core::GestureRecognizer({viewport_.width, viewport_.height});
    settings_ = {};
    page_ = Page::kHome;
    redraw_ = true;
    if (host.allocator != nullptr &&
        (from_snapshot_.surface.Create(*host.allocator, viewport_.width, viewport_.height,
                                       host.caps.format) != render::RenderStatus::kOk ||
         to_snapshot_.surface.Create(*host.allocator, viewport_.width, viewport_.height,
                                     host.caps.format) != render::RenderStatus::kOk)) {
      from_snapshot_.surface.Destroy();
      to_snapshot_.surface.Destroy();
    }
    return true;
  }

  bool Resize(const ExampleHostContext& host) override {
    const Settings saved_settings = settings_;
    const Page saved_page = page_;
    if (!Init(host)) {
      return false;
    }
    settings_ = saved_settings;
    page_ = saved_page;
    redraw_ = true;
    return true;
  }

  void Shutdown() override {
    transition_.Cancel();
    from_snapshot_ = {};
    to_snapshot_ = {};
    snapshot_list_.List().Clear();
    for (auto& arena : arenas_) {
      arena.Reset();
    }
    state_.Clear();
    kit_state_.Clear();
    layers_.Clear();
    hits_.Clear();
    next_hits_.Clear();
    gesture_.Reset();
    slider_ = core::kInvalidWidgetId;
    slider_dragging_ = false;
    scrollbar_opacity_ = 0;
    arena_index_ = 0;
    frame_ = 0;
    redraw_ = false;
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    redraw_ |= transition_.Step(dt_ms);
    const auto theme = SettingsTheme(settings_.theme != 0);
    redraw_ |= state_.StepAll(dt_ms, theme.motion_spring, kScrollConfig);
    const float opacity = IsScrolling()
                              ? std::min(1.0f, scrollbar_opacity_ + dt_ms / kScrollbarFadeInMs)
                              : std::max(0.0f, scrollbar_opacity_ - dt_ms / kScrollbarFadeOutMs);
    redraw_ |= opacity != scrollbar_opacity_;
    scrollbar_opacity_ = opacity;
  }

  bool NeedsRedraw() const override {
    return redraw_ || transition_.Active() || state_.HasActiveAnimations() ||
           kit_state_.HasActiveAnimations() ||
           scrollbar_opacity_ != (IsScrolling() ? 1.0f : 0.0f);
  }

  void OnInput(const InputEvent& event) override {
    if (transition_.Active() || event.type > InputEventType::kPointerUp) {
      return;
    }
    if (event.type == InputEventType::kPointerDown) {
      if (!OnScreen(event.pos)) {
        return;
      }
      const auto hit = hits_.HitTest(event.pos, layers_.MinInteractiveZLayer());
      const auto scope = HashId(PageTitle(page_));
      slider_ = hit == core::CombineId(scope, kBrightnessId) ||
                        hit == core::CombineId(scope, kVolumeId)
                    ? hit
                    : core::kInvalidWidgetId;
      slider_dragging_ = false;
    } else if (!gesture_.IsPointerDown()) {
      return;
    }

    GestureEvent gesture;
    const auto count = gesture_.ProcessPointer(event, &gesture, 1);
    const auto* routed_gesture = count == 0 ? nullptr : &gesture;
    if (slider_ != core::kInvalidWidgetId && RouteSlider(event, gesture)) {
      return;
    }
    InputEvent input = event;
    if (event.type == InputEventType::kPointerUp) {
      if (gesture.type == GestureType::kDragEnd || !OnScreen(event.pos)) {
        input.pos = {-1, -1};
      }
    }
    if (routed_gesture != nullptr && OnScreen(event.pos) &&
        layers_.ShouldDismissTopModal(*routed_gesture)) {
      Handle(Action::kCancel);
      redraw_ = true;
    } else {
      if (gesture.type == GestureType::kTap && !OnScreen(event.pos)) {
        routed_gesture = nullptr;
      }
      ApplyInput(input, routed_gesture);
    }
  }

  void Render(Canvas& canvas) override {
    redraw_ = false;
    if (viewport_.Empty()) {
      return;
    }
    if (transition_.Active()) {
      canvas.FillRect(HashId("settings.transition.bg"), viewport_,
                      SettingsTheme(settings_.theme != 0).bg);
      if (DrawPageSlide(canvas)) {
        return;
      }
      transition_.Cancel();
    }
    auto& arena = arenas_[arena_index_];
    arena_index_ = 1 - arena_index_;
    arena.Reset();
    BeginBuild();
    BuildScene(page_, &canvas, nullptr, nullptr, &arena, ScenePass::kLive);
  }

 private:
  bool DrawPageSlide(Canvas& canvas) const {
    // An integer translation lets the rasterizer copy matching RGB565 rows directly.
    const int width = viewport_.width;
    const int distance = std::lround(std::clamp(transition_.Progress(), 0.0f, 1.0f) * width);
    const int direction = transition_.Kind() == core::TransitionKind::kSlideLeft ? -1 : 1;
    const auto& from = from_snapshot_.surface;
    const auto& to = to_snapshot_.surface;
    return canvas.BlitSurface(kTransitionId, from.View(), {Coordinate(direction * distance), 0},
                              from.Version()) &&
           canvas.BlitSurface(kTransitionId + 1, to.View(),
                              {Coordinate(direction * (distance - width)), 0}, to.Version());
  }

  bool IsScrolling() const {
    const auto* slot = state_.Find(ScrollId(page_));
    return !layers_.HasModal() && slot != nullptr && slot->scroll.max_offset > 0 &&
           (slot->scroll.dragging || slot->scroll.active);
  }

  bool RouteSlider(const InputEvent& event, const GestureEvent& gesture) {
    if (gesture.type == GestureType::kDragStart &&
        std::abs(gesture.delta.y) >= std::abs(gesture.delta.x)) {
      slider_ = core::kInvalidWidgetId;
      return false;
    }
    const auto* hit = hits_.FindById(slider_);
    if (hit == nullptr || hit->bounds.Empty()) {
      slider_ = core::kInvalidWidgetId;
      return false;
    }
    const Rect bounds = hit->bounds;
    const render::Point point{
        Coordinate(std::clamp<int>(event.pos.x, bounds.x, bounds.Right() - 1)), bounds.y};
    if (gesture.type == GestureType::kDragStart ||
        (gesture.type == GestureType::kTap && OnScreen(event.pos))) {
      ApplyInput({.type = InputEventType::kPointerDown, .timestamp_ms = event.timestamp_ms,
                  .pos = point});
      slider_dragging_ = true;
    } else if (event.type == InputEventType::kPointerMove && slider_dragging_) {
      ApplyInput({.type = InputEventType::kPointerMove, .timestamp_ms = event.timestamp_ms,
                  .pos = point});
    }
    if (event.type == InputEventType::kPointerUp) {
      if (slider_dragging_) {
        ApplyInput(event);
      }
      slider_ = core::kInvalidWidgetId;
      slider_dragging_ = false;
    }
    return true;
  }

  void ApplyInput(const InputEvent& input, const GestureEvent* gesture = nullptr) {
    BeginBuild();
    Handle(BuildScene(page_, nullptr, &input, gesture, nullptr, ScenePass::kLive));
    redraw_ = true;
  }

  bool OnScreen(render::Point point) const {
    if (!viewport_.Contains({point.x, point.y, 1, 1})) {
      return false;
    }
    if (mask_ == nullptr) {
      return true;
    }
    const auto span = mask_->RowSpan(point.y);
    return point.x >= span.x_min && point.x < span.x_max;
  }

  void BeginBuild() {
    state_.BeginFrame(++frame_);
    kit_state_.BeginFrame(frame_);
  }

  bool IsRoundDisplay() const {
    if (mask_ == nullptr || viewport_.width <= 0 ||
        std::abs(viewport_.width - viewport_.height) > 4) {
      return false;
    }
    const auto span = mask_->RowSpan(0);
    return (span.x_max - span.x_min) * 2 < viewport_.width;
  }

  Rect HeaderBounds(Page page) const {
    const bool round = IsRoundDisplay();
    const bool compact = viewport_.height < 300;
    const bool home = page == Page::kHome;
    const int round_top = home ? std::clamp(viewport_.height / 16, 12, 24)
                               : std::clamp(viewport_.height / 14, 20, 32);
    const int y = round ? round_top : 8;
    const int preferred_height = home ? (compact ? 28 : 32) : (round ? 40 : 32);
    const int height = std::min(viewport_.height / 2, preferred_height);
    return {0, Coordinate(y), viewport_.width, Coordinate(height)};
  }

  Rect ScrollBounds(Page page, Rect header) const {
    const int width = viewport_.width;
    const bool home = page == Page::kHome;
    const auto content_y =
        Coordinate(std::min(header.Bottom() + (home ? kGroupGap : 4), viewport_.height - 1));
    const int16_t y = home ? 0 : content_y;
    const auto height = Coordinate(viewport_.height - y);
    if (!IsRoundDisplay()) {
      const auto inset = Coordinate(std::min((width - 1) / 2, std::clamp(width / 24, 4, 24)));
      return {inset, y, Coordinate(width - inset), height};
    }
    const auto top_span = mask_->RowSpan(content_y);
    const int safe_width = 2 * std::min(width / 2 - top_span.x_min,
                                        top_span.x_max - width / 2) - 8;
    const int arc_clearance = ArcRadius(viewport_) * 173 / 100 - 20;
    const int body_width = std::max(1, std::min({width * 72 / 100, arc_clearance, safe_width}));
    return {Coordinate((width - body_width) / 2), y, Coordinate(body_width), height};
  }

  int RoundEndPadding(Rect column) const {
    int inside = viewport_.height / 2;
    int outside = viewport_.height;
    while (inside + 1 < outside) {
      const int row = (inside + outside) / 2;
      const auto span = mask_->RowSpan(Coordinate(row));
      if (span.x_min <= column.x - 2 && span.x_max >= column.Right() + 2) {
        inside = row;
      } else {
        outside = row;
      }
    }
    const int end_gap = viewport_.height < 300 ? kListEndGap : 2 * kListEndGap;
    return viewport_.height - inside + end_gap;
  }

  int16_t ContentWidth(Rect scroll) const {
    return !IsRoundDisplay() ? Coordinate(scroll.width - scroll.x) : scroll.width;
  }

  Rect DialogBounds() const {
    const auto body = ScrollBounds(page_, HeaderBounds(page_));
    const int width = std::min<int>(ContentWidth(body), 272);
    const int height =
        std::min<int>(128, viewport_.height * (!IsRoundDisplay() ? 88 : 60) / 100);
    return {Coordinate((viewport_.width - width) / 2), Coordinate((viewport_.height - height) / 2),
            Coordinate(width), Coordinate(height)};
  }

  Action BuildScene(Page page, Canvas* canvas, const InputEvent* input, const GestureEvent* gesture,
                    render::FrameArena* arena, ScenePass pass) {
    const bool live = pass == ScenePass::kLive;
    const bool has_modal = layers_.HasModal();
    auto theme = SettingsTheme(settings_.theme != 0);
    if (pass == ScenePass::kPageEntry) {
      theme.animate_widgets = false;
    }
    if (canvas != nullptr) {
      canvas->FillRect(HashId("settings.background"), viewport_, theme.bg);
    }
    if (live) {
      next_hits_.Clear();
    }
    kit::PageContext context{
        .canvas = canvas, .state_store = &state_,
        .prev_hits = live ? &hits_ : nullptr,
        .next_hits = live ? &next_hits_ : nullptr,
        .input = input, .gesture = gesture, .theme = &theme, .styles = &SettingsStyles(),
        .min_z_layer = layers_.MinInteractiveZLayer(), .kit_state = &kit_state_,
        .frame_arena = arena};

    const Rect header = HeaderBounds(page);
    const Rect scroll = ScrollBounds(page, header);
    Action action =
        page == Page::kHome ? Action::kNone : BuildPageHeader(page, context, header, scroll);
    if (auto next = DrawContents(page, context, scroll, header); next != Action::kNone) {
      action = next;
    }
    if (canvas != nullptr && live && scrollbar_opacity_ > 0) {
      DrawScrollbar(*canvas, page, scroll, theme);
    }
    if (has_modal) {
      action = BuildResetModal(context);
    }
    if (live) {
      std::swap(hits_, next_hits_);
    }
    return action;
  }

  Action BuildPageHeader(Page page, kit::PageContext context, Rect header, Rect body) {
    const bool round = IsRoundDisplay();
    header.width = body.width;
    header.x = body.x;
    if (round) {
      const auto span = mask_->RowSpan(Coordinate(header.y + header.height / 3));
      const int half_width = std::min(viewport_.width / 2 - span.x_min,
                                      span.x_max - viewport_.width / 2);
      header.width = Coordinate(std::clamp(2 * half_width - 8, 1, int{body.width}));
      header.x = Coordinate((viewport_.width - header.width) / 2);
    }
    const int offset = std::clamp(viewport_.width / 56, 4, 8);
    header.x = Coordinate(std::max(0, header.x - offset));
    context.viewport = header;
    PageBuilder builder(context);
    builder.PushId(PageTitle(page));
    const auto result = builder.HeaderBar({.id = HashId("header"), .title = PageTitle(page),
                                           .back_icon = &kBackChevron,
                                           .center_title = round && header.width >= 140,
                                           .height = header.height});
    return result.back_clicked ? Action::kBack : Action::kNone;
  }

  Action DrawContents(Page page, kit::PageContext context, Rect view, Rect header) {
    const bool round = IsRoundDisplay();
    const int16_t width = ContentWidth(view);
    const bool compact = viewport_.height < 300;
    const auto& metrics = compact ? kCompactDetail : kTallDetail;
    context.viewport = view;
    PageBuilder builder(context);
    builder.PushId(PageTitle(page));
    Action action = Action::kNone;
    builder.ScrollView({.id = kScrollId, .gap = kGroupGap, .show_scrollbar = false,
                        .scroll_config = kScrollConfig}, [&] {
      switch (page) {
        case Page::kHome:
          builder.VStack({.gap = 0, .width = width, .height = Coordinate(header.Bottom())}, [&] {
            builder.Spacer(header.y);
            builder.HeaderBar({.id = HashId("header"), .title = PageTitle(Page::kHome),
                               .show_back = false, .center_title = true, .height = header.height});
          });
          action = DrawHome(builder, width, compact ? 48 : 64, compact);
          break;
        case Page::kDisplay:
          SettingsGroup(builder, nullptr, width,
                        metrics.level + 2 * metrics.choice + 2 + kAppearanceBottomGap, [&] {
            char brightness[8];
            std::snprintf(brightness, sizeof(brightness), "%d%%",
                          static_cast<int>(settings_.brightness));
            builder.SliderItem({.id = kBrightnessId, .label = "Brightness",
                                .value_text = brightness,
                                .value = Binding<float>::FromPointer(&settings_.brightness),
                                .step = 1, .height = metrics.level});
            builder.Divider(kRowDivider);
            ChoiceRow(builder, "Appearance", kThemeOptions, settings_.theme, metrics.choice);
            builder.Spacer(kAppearanceBottomGap);
            builder.Divider(kRowDivider);
            ChoiceRow(builder, "Auto sleep", kSleepOptions, settings_.auto_sleep, metrics.choice);
          });
          break;
        case Page::kSound:
          SettingsGroup(builder, nullptr, width, metrics.level + 3 * metrics.toggle + 3, [&] {
            char volume[8];
            std::snprintf(volume, sizeof(volume), "%d%%", static_cast<int>(settings_.volume));
            builder.SliderItem({.id = kVolumeId, .label = "Volume", .value_text = volume,
                                .value = Binding<float>::FromPointer(&settings_.volume),
                                .step = 1, .height = metrics.level});
            builder.Divider(kRowDivider);
            builder.SwitchItem({.id = HashId("touch_sounds"), .title = "Touch sounds",
                                .value = Binding<bool>::FromPointer(&settings_.touch_sounds),
                                .height = metrics.toggle});
            builder.Divider(kRowDivider);
            builder.SwitchItem({.id = HashId("haptics"), .title = "Haptics",
                                .value = Binding<bool>::FromPointer(&settings_.haptics),
                                .height = metrics.toggle});
            builder.Divider(kRowDivider);
            builder.SwitchItem({.id = HashId("mute"), .title = "Mute",
                                .value = Binding<bool>::FromPointer(&settings_.mute),
                                .height = metrics.toggle});
          });
          break;
        case Page::kSystem:
          action = DrawSystem(builder, width, metrics);
          break;
        case Page::kAbout:
          DrawAbout(builder, width, metrics);
          break;
      }
      const int end_padding = round ? RoundEndPadding(view) : kListEndGap;
      builder.Spacer(Coordinate(std::max(1, end_padding - kGroupGap)));
    });
    return action;
  }

  Action DrawHome(PageBuilder& builder, int16_t width, int16_t row_height, bool compact_height) {
    Action action = Action::kNone;
    const bool narrow = width < 200;
    const auto row = [&](const char* title, const char* subtitle, const char* value,
                         const render::AlphaMaskAsset* icon, Action next) {
      if (builder.ListItem({.id = HashId(title), .title = title, .subtitle = subtitle,
                            .trailing_text = value,
                            .icon = icon, .show_chevron = true, .height = row_height}).clicked) {
        action = next;
      }
    };
    char brightness[8];
    char volume[8];
    std::snprintf(brightness, sizeof(brightness), "%d%%", static_cast<int>(settings_.brightness));
    std::snprintf(volume, sizeof(volume), "%d%%", static_cast<int>(settings_.volume));
    const auto theme_binding = Binding<bool>::FromCallbacks(
        &settings_.theme, [](const void* data) { return *static_cast<const int*>(data) == 0; },
        [](void* data, const bool& dark) { *static_cast<int*>(data) = dark ? 0 : 1; });
    auto divider = kRowDivider;
    if (assets::IconDisplay() != nullptr && width >= 120) {
      divider.inset_left += 28;
    }
    SettingsGroup(builder, nullptr, width, 3 * row_height + 2, [&] {
      row("Display", narrow ? "Brightness" : "Brightness and sleep", brightness,
          assets::IconDisplay(), Action::kDisplay);
      builder.Divider(divider);
      row("Sound", narrow ? "Volume" : "Volume and feedback", settings_.mute ? "Muted" : volume,
          assets::IconSound(), Action::kSound);
      builder.Divider(divider);
      builder.SwitchItem({.id = HashId("appearance"), .title = narrow ? "Theme" : "Appearance",
                          .subtitle = kThemeOptions[settings_.theme], .icon = assets::IconTheme(),
                          .value = theme_binding, .height = row_height});
    });
    SettingsGroup(builder, compact_height ? nullptr : "General", width, 2 * row_height + 1, [&] {
      row("System", narrow ? "Connectivity" : "Connectivity and reset", nullptr,
          assets::IconSystem(), Action::kSystem);
      builder.Divider(divider);
      row("About", narrow ? "Display info" : "Device and display info", nullptr,
          assets::IconAbout(), Action::kAbout);
    });
    return action;
  }

  Action DrawSystem(PageBuilder& builder, int16_t width, const DetailMetrics& metrics) {
    SettingsGroup(builder, nullptr, width, metrics.toggle + metrics.choice + 1, [&] {
      builder.SwitchItem({.id = HashId("bluetooth"), .title = "Bluetooth",
                          .value = Binding<bool>::FromPointer(&settings_.bluetooth),
                          .height = metrics.toggle});
      builder.Divider(kRowDivider);
      ChoiceRow(builder, "Network mode", kNetworkOptions, settings_.network, metrics.choice);
    });
    bool reset_clicked = false;
    builder.WithTheme([](kit::Theme& theme) { theme.text_primary = theme.danger; }, [&] {
      reset_clicked =
          builder.Button({.id = HashId("factory_reset"), .label = "Factory reset",
                          .width = width, .height = 42}).clicked;
    });
    return reset_clicked ? Action::kReset : Action::kNone;
  }

  void DrawAbout(PageBuilder& builder, int16_t width, const DetailMetrics& metrics) const {
    char resolution[20];
    std::snprintf(resolution, sizeof(resolution), "%d x %d", viewport_.width, viewport_.height);
    SettingsGroup(builder, nullptr, width, 56 + 3 * metrics.value + 3, [&] {
      builder.VStack({.gap = 0, .padding = kRowInset, .height = 56}, [&] {
        builder.Label({.text = "Mooncake UI", .role = TextRole::kTitle, .height = 24,
                       .ellipsis = true});
        builder.Label({.text = "Settings demo", .role = TextRole::kCaption, .height = 16,
                       .ellipsis = true});
      });
      builder.Divider(kRowDivider);
      builder.ListItem({.title = "Resolution", .trailing_text = resolution,
                        .height = metrics.value, .interactive = false});
      builder.Divider(kRowDivider);
      builder.ListItem({.title = "Frame mode", .trailing_text = "Direct",
                        .height = metrics.value, .interactive = false});
      builder.Divider(kRowDivider);
      builder.ListItem({.title = "Display", .trailing_text = IsRoundDisplay() ? "Round"
                                                                              : "Rectangular",
                        .height = metrics.value, .interactive = false});
    });
  }

  Action BuildResetModal(kit::PageContext context) const {
    context.z_layer = kModalLayer;
    context.viewport = viewport_;
    {
      PageBuilder backdrop(context);
      backdrop.Backdrop({.id = HashId("settings.backdrop"),
                         .fallback_tint = render::Color::FromHex(0, 164)});
    }
    context.viewport = layers_.TopModal()->content_bounds;
    PageBuilder dialog(context);
    const auto result = dialog.AlertDialog({.id = kModalId, .title = "Reset settings?",
                                            .message = "Restore all settings to their defaults.",
                                            .cancel_label = "Cancel", .confirm_label = "Confirm",
                                            .confirm_variant = kit::ButtonVariant::kDestructive,
                                            .height = context.viewport.height});
    if (result.cancelled) {
      return Action::kCancel;
    }
    return result.confirmed ? Action::kConfirm : Action::kNone;
  }

  void DrawScrollbar(Canvas& canvas, Page page, Rect viewport, const kit::Theme& theme) const {
    const auto* slot = state_.Find(ScrollId(page));
    if (slot == nullptr || slot->scroll.max_offset <= 0) {
      return;
    }
    const auto& state = slot->scroll;
    const float clamped_offset = std::clamp(state.offset, state.min_offset, state.max_offset);
    const float overscroll = std::abs(state.offset - clamped_offset);
    const float stretch = std::min(1.0f, overscroll / kScrollConfig.max_overscroll);
    constexpr float kMaxThumbCompression = 0.5f;
    const float range = state.max_offset - state.min_offset;
    const float fraction = viewport.height / (viewport.height + range) *
                           (1.0f - kMaxThumbCompression * stretch);
    const float offset = (clamped_offset - state.min_offset) / range;
    const auto fade = [this](render::Color color) {
      color.a = static_cast<uint8_t>(std::lround(color.a * scrollbar_opacity_));
      return color;
    };
    if (!IsRoundDisplay()) {
      constexpr int16_t kWidth = 3;
      const auto length = Coordinate(std::clamp<int>(std::lround(viewport.height * fraction),
                                                    std::min<int>(12, viewport.height),
                                                    viewport.height));
      const auto y = Coordinate(viewport.y + std::lround((viewport.height - length) * offset));
      canvas.RoundRect(kit::SubDrawId(ScrollId(page), 0),
                       {Coordinate(viewport.Right() - kWidth), y, kWidth, length}, kWidth / 2,
                       fade(state.dragging ? theme.focus_ring : theme.text_secondary));
      return;
    }
    const int radius = ArcRadius(viewport_);
    if (radius <= 0) {
      return;
    }
    constexpr int16_t kStart = -300;
    constexpr int16_t kEnd = 300;
    constexpr int kLength = kEnd - kStart;
    const auto length = std::clamp<int>(std::lround(kLength * fraction), 140, kLength);
    const int travel = kLength - length;
    const auto start = Coordinate(kStart + static_cast<int>(std::lround(offset * travel)));
    const render::Point center{Coordinate(viewport_.width / 2), Coordinate(viewport_.height / 2)};
    canvas.Arc(HashId("settings.arc.track"), center, Coordinate(radius), 3, kStart, kEnd,
               fade(theme.border));
    canvas.Arc(HashId("settings.arc.thumb"), center, Coordinate(radius), 3, start,
               Coordinate(start + length), fade(theme.accent));
  }

  void Handle(Action action) {
    switch (action) {
      case Action::kNone:
        break;
      case Action::kBack:
        Navigate(Page::kHome);
        break;
      case Action::kDisplay:
        Navigate(Page::kDisplay);
        break;
      case Action::kSound:
        Navigate(Page::kSound);
        break;
      case Action::kSystem:
        Navigate(Page::kSystem);
        break;
      case Action::kAbout:
        Navigate(Page::kAbout);
        break;
      case Action::kReset:
        layers_.Push({.id = kModalId, .z_layer = kModalLayer, .modal = true,
                      .dismiss_on_outside = true, .content_bounds = DialogBounds()});
        break;
      case Action::kConfirm:
        settings_ = {};
        layers_.Pop();
        BuildScene(page_, nullptr, nullptr, nullptr, nullptr, ScenePass::kPageEntry);
        break;
      case Action::kCancel:
        layers_.Pop();
        break;
    }
    if (action != Action::kNone) {
      BuildScene(page_, nullptr, nullptr, nullptr, nullptr, ScenePass::kLive);
    }
  }

  void Navigate(Page next) {
    if (auto* slot = state_.Find(ScrollId(page_))) {
      auto& scroll = slot->scroll;
      scroll.offset = std::clamp(scroll.offset, 0.0f, scroll.max_offset);
      scroll.EndDrag(0.0f);
    }
    scrollbar_opacity_ = 0;
    const Page previous = std::exchange(page_, next);
    if (!PrepareSnapshots(previous, next)) {
      return;
    }
    transition_.Start({.kind = next == Page::kHome ? core::TransitionKind::kSlideRight
                                                   : core::TransitionKind::kSlideLeft,
                       .spring = kTransitionSpring});
  }

  SnapshotKey SnapshotFor(Page page) const {
    const auto* slot = state_.Find(ScrollId(page));
    return {page, settings_, slot == nullptr ? 0.0f : slot->scroll.offset};
  }

  bool PrepareSnapshots(Page previous, Page next) {
    const auto from_key = SnapshotFor(previous);
    const auto to_key = SnapshotFor(next);
    if (to_snapshot_.key == from_key || from_snapshot_.key == to_key) {
      std::swap(from_snapshot_, to_snapshot_);
    }
    const bool at_rest = !state_.HasActiveAnimations();
    const bool from_ready = from_snapshot_.surface.Valid() &&
                            ((at_rest && from_snapshot_.key == from_key) ||
                             Capture(from_key, from_snapshot_, ScenePass::kOutgoingSnapshot,
                                     at_rest));
    if (!from_ready || to_snapshot_.key == to_key) {
      BuildScene(next, nullptr, nullptr, nullptr, nullptr, ScenePass::kPageEntry);
      return from_ready;
    }
    return Capture(to_key, to_snapshot_, ScenePass::kPageEntry, true);
  }

  bool Capture(const SnapshotKey& key, PageSnapshot& snapshot, ScenePass pass, bool cacheable) {
    snapshot.key.reset();
    auto& list = snapshot_list_.List();
    list.Clear();
    auto& arena = arenas_[2];
    arena.Reset();
    Canvas canvas(list, viewport_);
    BuildScene(key.page, &canvas, nullptr, nullptr, &arena, pass);
    if (snapshot.surface.RenderTo(rasterizer_, list, {}, false) != render::RenderStatus::kOk) {
      return false;
    }
    if (cacheable) {
      snapshot.key = key;
    }
    return true;
  }

  Rect viewport_{};
  const render::IMaskSpanProvider* mask_ = nullptr;
  Page page_ = Page::kHome;
  Settings settings_{};
  bool redraw_ = false;
  WidgetId slider_ = core::kInvalidWidgetId;
  bool slider_dragging_ = false;
  float scrollbar_opacity_ = 0;
  std::size_t arena_index_ = 0;
  uint32_t frame_ = 0;
  core::GestureRecognizer gesture_{{}};
  std::array<core::HitEntry, 32> hit_buffer_{};
  std::array<core::HitEntry, 32> next_hit_buffer_{};
  core::HitRegistry hits_{hit_buffer_.data(), hit_buffer_.size()};
  core::HitRegistry next_hits_{next_hit_buffer_.data(), next_hit_buffer_.size()};
  std::array<core::WidgetStateSlot, 72> state_buffer_{};
  core::UiStateStore state_{state_buffer_.data(), state_buffer_.size()};
  kit::KitStateStore kit_state_;
  core::LayerEntry modal_{};
  core::LayerStack layers_{&modal_, 1};
  std::array<std::byte, 2048> arena_storage_[3]{};
  render::FrameArena arenas_[3]{
      {arena_storage_[0].data(), arena_storage_[0].size()},
      {arena_storage_[1].data(), arena_storage_[1].size()},
      {arena_storage_[2].data(), arena_storage_[2].size()},
  };
  core::SnapshotTransition transition_;
  PageSnapshot from_snapshot_;
  PageSnapshot to_snapshot_;
  render::SoftwareRasterizer rasterizer_;
  render::StaticDisplayList<256> snapshot_list_;
};

}  // namespace
}  // namespace l3_settings

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static l3_settings::SettingsApp app;
  return app;
}

}  // namespace mcui::examples
