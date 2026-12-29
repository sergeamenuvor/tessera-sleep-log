#include "sleep_log.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace esphome::sleep_log {

using tessera::Font;
namespace ui = tessera::ui;

static constexpr uint32_t DAY = 86400;

// One sleep; end 0 while it still goes on.
struct Sleep {
  uint32_t start, end;
};
using Sleeps = tessera::List<Sleep>;

// The lists of the sensor, newest first.
static void read(JsonObjectConst data, Sleeps &out) {
  out.clear();
  JsonArrayConst starts = data["attributes"]["starts"], ends = data["attributes"]["ends"];
  for (size_t i = 0; i < starts.size() && i < ends.size(); ++i) {
    const uint32_t start = static_cast<uint32_t>(starts[i] | 0.0);
    if (start) out.push_back({start, static_cast<uint32_t>(ends[i] | 0.0)});
  }
}

static uint32_t since(uint32_t from, uint32_t to) { return to > from ? to - from : 0; }

// "11 h 13 min", "45 min".
static std::string length_text(const tessera::Plugin *plugin, uint32_t seconds) {
  const uint32_t minutes = seconds / 60;
  const std::string m = std::to_string(minutes % 60);
  if (minutes < 60) return tessera::fill(plugin->text("min"), "m", m);
  return tessera::fill(tessera::fill(plugin->text("hm"), "h", std::to_string(minutes / 60)).c_str(), "m", m);
}

// "11:13", where the words do not fit.
static std::string short_length(uint32_t seconds) {
  char out[16];
  snprintf(out, sizeof(out), "%u:%02u", static_cast<unsigned>(seconds / 3600), static_cast<unsigned>(seconds / 60 % 60));
  return out;
}

// The noon at or before a moment, on the screen's own clock.
static uint32_t noon_before(uint32_t at) {
  const tessera::LocalTime t = tessera::local_time(at);
  const int32_t past = (t.hour - 12) * 3600 + t.minute * 60 + t.second;
  return at - static_cast<uint32_t>(past >= 0 ? past : past + static_cast<int32_t>(DAY));
}

// ---- The tile: asleep or awake, since when, and the last sleeps where there is room ----
class LogTile : public tessera::Tile {
 public:
  explicit LogTile(const SleepLog *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    entity_ = c.entity;
    tile_ = c.tile;
    name_text_ = c.name;
    width_ = c.width;
    height_ = c.height;
    const int gap = ui::px(ui::large() ? 14 : 8);
    row_ = ui::line_height(Font::BODY) + ui::px(ui::large() ? 8 : 4);
    const int block = ui::line_height(Font::TITLE) + ui::line_height(Font::VALUE) + ui::line_height(Font::BODY);
    // The rows stand under the status where two fit there, else beside it on a wide tile.
    int x = 0, y = 0, rows = (height_ - block - gap) / row_;
    if (rows >= 2) {
      head_w_ = width_;
      head_h_ = block;
      y = block + gap;
    } else if (c.columns >= 2) {
      head_w_ = (width_ - gap) * 2 / 5;
      head_h_ = height_;
      x = head_w_ + gap;
      rows = height_ / row_;
      y = (height_ - rows * row_) / 2;
    } else {
      head_w_ = width_;
      head_h_ = height_;
      rows = 0;
    }
    count_ = std::clamp(rows, 0, MAX_ROWS);
    rows_w_ = width_ - x;

    const int dot = ui::px(ui::large() ? 12 : 8), title = ui::line_height(Font::TITLE);
    dot_ = ui::block(c.parent, theme::MUTED);
    lv_obj_set_size(dot_, dot, dot);
    lv_obj_set_style_radius(dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_pos(dot_, 0, (title - dot) / 2);
    name_ = ui::label(c.parent, Font::TITLE, theme::INK);
    lv_obj_set_width(name_, std::max(1, head_w_ - dot - ui::px(6)));
    lv_obj_set_pos(name_, dot + ui::px(6), 0);
    big_ = ui::label(c.parent, Font::VALUE, theme::INK);
    lv_obj_set_width(big_, head_w_);
    under_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_width(under_, head_w_);
    lv_obj_set_pos(under_, 0, head_h_ - ui::line_height(Font::BODY));

    for (int i = 0; i < count_; ++i) {
      Row &r = rows_[i];
      r.day = ui::label(c.parent, Font::BODY, theme::MUTED);
      r.times = ui::label(c.parent, Font::BODY, theme::INK);
      r.length = ui::label(c.parent, Font::BODY, theme::MUTED);
      r.x = x;
      r.y = y + i * row_;
    }
  }

  void on_state(JsonObjectConst data) override {
    const char *state = data["state"] | "";
    known_ = std::string(state) == "asleep" || std::string(state) == "awake";
    chosen_ = *state != 0;
    read(data, sleeps_);
  }

  void on_tick(uint32_t now) override {
    ui::set_text(name_, name_text_);
    if (!known_ || sleeps_.empty() || !now) {
      ui::set_fill(dot_, tessera::Tone::NORMAL, theme::MUTED);
      big(plugin_->text(!chosen_ ? "choose" : known_ && now ? "none" : "waiting"));
      ui::set_text(under_, "");
    } else {
      const Sleep &last = sleeps_[0];
      const bool asleep = !last.end;
      const uint32_t at = asleep ? last.start : last.end;
      ui::set_fill(dot_, tessera::Tone::NORMAL, asleep ? theme::MARK_PURPLE : theme::MARK_AMBER);
      big(tessera::clock_text(at));
      const std::string word = plugin_->text(asleep ? "asleep" : "awake");
      const std::string whole = word + " · " + length_text(plugin_, since(at, now));
      const std::string brief = word + " " + short_length(since(at, now));
      ui::set_text(under_, ui::text_width(whole, Font::BODY) <= head_w_ ? whole : brief);
    }
    rows(now);
  }

  void on_theme() override {
    ui::set_color(name_, theme::INK);
    ui::set_color(big_, theme::INK);
    ui::set_color(under_, theme::MUTED);
    for (int i = 0; i < count_; ++i) {
      ui::set_color(rows_[i].day, theme::MUTED);
      ui::set_color(rows_[i].times, theme::INK);
      ui::set_color(rows_[i].length, theme::MUTED);
    }
    on_tick(tessera::epoch());
  }

  void on_tap() override {
    if (chosen_) tessera::open_card(plugin_->plugin_id(), "week", entity_, tile_);
  }

 private:
  static constexpr int MAX_ROWS = 10;
  struct Row {
    lv_obj_t *day{}, *times{}, *length{};
    int x = 0, y = 0;
  };

  // The largest font the words fit in, in the middle between the name and the line under it.
  void big(const std::string &words) {
    const int top = ui::line_height(Font::TITLE), room = head_h_ - top - ui::line_height(Font::BODY);
    Font face = Font::BODY;
    for (Font f : {Font::VALUE, Font::HEADLINE, Font::TITLE, Font::BODY_LARGE})
      if (ui::text_width(words, f) <= head_w_ && ui::line_height(f) <= room) {
        face = f;
        break;
      }
    ui::set_font(big_, face);
    ui::set_text(big_, words);
    lv_obj_set_pos(big_, 0, top + std::max(0, (room - ui::line_height(face)) / 2));
  }

  // The words of a row. Every row takes the same form, so the columns line up: the form is the first in which all fit.
  struct Words {
    std::string day, times, length;
  };
  Words words(const Sleep &s, uint32_t now, int form) const {
    const uint32_t slept = since(s.start, s.end ? s.end : now);
    std::string day = tessera::date_text(s.start);
    if (form >= 2) day = day.substr(0, day.find(' '));
    return {form >= 4 ? "" : day,
            tessera::clock_text(s.start) + " - " + (s.end ? tessera::clock_text(s.end) : std::string(plugin_->text("now"))),
            form >= 3 ? "" : form >= 1 ? short_length(slept) : length_text(plugin_, slept)};
  }

  void rows(uint32_t now) {
    const int shown = known_ && now ? std::min(count_, static_cast<int>(sleeps_.size())) : 0;
    const int gap = ui::px(ui::large() ? 14 : 8);
    auto wide = [](const std::string &text) { return text.empty() ? 0 : ui::text_width(text, Font::BODY) + 2; };
    int form = 0, day_w = 0, times_w = 0, length_w = 0;
    for (;; ++form) {
      day_w = times_w = length_w = 0;
      for (int i = 0; i < shown; ++i) {
        const Words w = words(sleeps_[i], now, form);
        day_w = std::max(day_w, wide(w.day));
        times_w = std::max(times_w, wide(w.times));
        length_w = std::max(length_w, wide(w.length));
      }
      if (form == 4 || day_w + (day_w ? gap : 0) + times_w + (length_w ? gap : 0) + length_w <= rows_w_) break;
    }
    const int left = day_w ? day_w + gap : 0;
    for (int i = 0; i < count_; ++i) {
      const Row &r = rows_[i];
      const Words w = i < shown ? words(sleeps_[i], now, form) : Words{};
      const int own = wide(w.length);
      place(r.day, w.day, r.x, r.y, day_w);
      place(r.times, w.times, r.x + left, r.y, std::min(times_w, rows_w_));
      place(r.length, w.length, r.x + rows_w_ - own, r.y, own);
    }
  }

  static void place(lv_obj_t *label, const std::string &text, int x, int y, int width) {
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, std::max(1, width));
    ui::set_text(label, text);
  }

  const SleepLog *plugin_;
  std::string entity_, name_text_;
  Sleeps sleeps_;
  bool known_ = false, chosen_ = false;
  int tile_ = -1, width_ = 0, height_ = 0, head_w_ = 0, head_h_ = 0, rows_w_ = 0, row_ = 0, count_ = 0;
  lv_obj_t *dot_{}, *name_{}, *big_{}, *under_{};
  Row rows_[MAX_ROWS];
};

// ---- The card: the last 7 days as bars, a row from noon to noon ----
class WeekCard : public tessera::Card {
 public:
  explicit WeekCard(const SleepLog *plugin) : plugin_(plugin) {}

  void open(const tessera::CardContext &c) override {
    const int gap = ui::px(ui::large() ? 12 : 6), line = ui::line_height(Font::BODY);
    const int day_w = ui::text_width("Wed 28", Font::BODY) + gap, total_w = ui::text_width("00:00", Font::BODY) + 2;
    track_x_ = day_w;
    track_w_ = c.width - day_w - total_w - gap;
    const int step = std::min((c.height - line - gap) / DAYS, line * 5 / 2);
    bar_h_ = std::max(ui::px(6), std::min(line, step * 3 / 5));
    // The hours over the bars.
    for (int i = 0; i < 3; ++i) {
      hours_[i] = ui::label(c.parent, Font::BODY, theme::MUTED);
      lv_obj_set_y(hours_[i], 0);
    }
    for (int i = 0; i < DAYS; ++i) {
      const int y = line + gap + i * step;
      Day &d = days_[i];
      d.label = ui::label(c.parent, Font::BODY, theme::MUTED);
      lv_obj_set_width(d.label, day_w - 2);
      lv_obj_set_pos(d.label, 0, y + (step - line) / 2);
      d.track = ui::block(c.parent, theme::TRACK);
      lv_obj_set_size(d.track, track_w_, bar_h_);
      lv_obj_set_pos(d.track, track_x_, y + (step - bar_h_) / 2);
      for (auto &bar : d.bars) {
        bar = ui::block(c.parent, theme::MARK_PURPLE);
        lv_obj_set_y(bar, y + (step - bar_h_) / 2);
        lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
      }
      d.total = ui::label(c.parent, Font::BODY, theme::INK);
      lv_obj_set_width(d.total, total_w);
      lv_obj_set_style_text_align(d.total, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_set_pos(d.total, c.width - total_w, y + (step - line) / 2);
    }
  }

  void on_state(JsonObjectConst data) override {
    read(data, sleeps_);
    minute_ = 0;
  }

  void on_tick(uint32_t now) override {
    if (!now || now / 60 == minute_) return;
    minute_ = now / 60;
    uint32_t from = noon_before(now), to = from + DAY;
    for (int i = 0; i < 3; ++i) {  // 18:00, 00:00 and 06:00
      const std::string words = tessera::clock_text(from + DAY / 4 * (i + 1));
      const int w = ui::text_width(words, Font::BODY) + 2;
      lv_obj_set_width(hours_[i], w);
      lv_obj_set_x(hours_[i], track_x_ + track_w_ * (i + 1) / 4 - w / 2);
      ui::set_text(hours_[i], words);
    }
    for (Day &d : days_) {
      paint(d, from, to, now);
      to = from;
      from = noon_before(from - 1);  // also right over a change to or from summer time
    }
  }

  void on_theme() override {
    for (auto *l : hours_) ui::set_color(l, theme::MUTED);
    for (Day &d : days_) {
      ui::set_color(d.label, theme::MUTED);
      ui::set_color(d.total, theme::INK);
      ui::set_fill(d.track, tessera::Tone::NORMAL, theme::TRACK);
      for (auto *bar : d.bars) ui::set_fill(bar, tessera::Tone::NORMAL, theme::MARK_PURPLE);
    }
  }

 private:
  static constexpr int DAYS = 7, BARS = 6;
  struct Day {
    lv_obj_t *label{}, *track{}, *total{}, *bars[BARS]{};
  };

  void paint(Day &d, uint32_t from, uint32_t to, uint32_t now) {
    const std::string date = tessera::date_text(from);  // "Mon 28 Dec" without its month
    ui::set_text(d.label, date.substr(0, date.rfind(' ')));
    uint32_t total = 0;
    int used = 0;
    for (const Sleep &s : sleeps_) {
      const uint32_t a = std::max(s.start, from), b = std::min(s.end ? s.end : now, to);
      if (b <= a) continue;
      total += b - a;
      if (used == BARS) continue;
      const int x = static_cast<int>(static_cast<uint64_t>(a - from) * track_w_ / (to - from));
      const int w = static_cast<int>(static_cast<uint64_t>(b - a) * track_w_ / (to - from));
      lv_obj_set_x(d.bars[used], track_x_ + x);
      lv_obj_set_size(d.bars[used], std::max(2, w), bar_h_);
      lv_obj_remove_flag(d.bars[used++], LV_OBJ_FLAG_HIDDEN);
    }
    for (; used < BARS; ++used) lv_obj_add_flag(d.bars[used], LV_OBJ_FLAG_HIDDEN);
    ui::set_text(d.total, total ? short_length(total) : "-");
  }

  const SleepLog *plugin_;
  Sleeps sleeps_;
  uint32_t minute_ = 0;
  int track_x_ = 0, track_w_ = 0, bar_h_ = 0;
  lv_obj_t *hours_[3]{};
  Day days_[DAYS];
};

void SleepLog::setup() {
  add_tile("log", [this]() { return new LogTile(this); });
  add_card("week", [this]() { return new WeekCard(this); });
}

}  // namespace esphome::sleep_log
