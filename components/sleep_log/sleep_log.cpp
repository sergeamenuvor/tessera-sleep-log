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

// ---- The card: the last 7 days over the whole glass, a row from noon to noon, each sleep a bar with its times ----
class WeekCard : public tessera::Card {
 public:
  explicit WeekCard(const SleepLog *plugin) : plugin_(plugin) {}

  void open(const tessera::CardContext &c) override {
    width_ = c.width;
    const int line = ui::line_height(Font::BODY);
    top_ = line + ui::px(ui::large() ? 8 : 3);
    step_ = (c.height - top_) / DAYS;
    words_ = step_ >= 3 * ui::line_height(Font::BODY_LARGE) ? Font::BODY_LARGE : Font::BODY;
    const int gap = ui::px(ui::large() ? 14 : 6), high = ui::line_height(words_);
    const int day_w = ui::text_width("Wed 28", words_) + 2, total_w = ui::text_width("00:00", words_) + 2;
    track_x_ = day_w + gap;
    track_w_ = width_ - track_x_ - total_w - gap;
    for (auto &hour : hours_) {
      hour = ui::label(c.parent, Font::BODY, theme::MUTED);
      lv_obj_set_y(hour, 0);
    }
    for (int i = 0; i < DAYS; ++i) {
      const int y = top_ + i * step_;
      Day &d = days_[i];
      d.y = y;
      d.label = ui::label(c.parent, words_, theme::MUTED);
      lv_obj_set_width(d.label, day_w);
      lv_obj_set_pos(d.label, 0, y + (step_ - high) / 2);
      d.track = ui::block(c.parent, theme::TRACK);
      for (int n = 0; n < BARS; ++n) {
        d.bars[n] = ui::block(c.parent, theme::MARK_PURPLE);
        lv_obj_add_flag(d.bars[n], LV_OBJ_FLAG_HIDDEN);
        d.times[n] = ui::label(c.parent, Font::BODY, theme::INK);
        d.ends[n] = ui::label(c.parent, Font::BODY, theme::INK);
      }
      d.total = ui::label(c.parent, words_, theme::INK);
      lv_obj_set_width(d.total, total_w);
      lv_obj_set_style_text_align(d.total, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_set_pos(d.total, width_ - total_w, y + (step_ - high) / 2);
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
      find(d, from, to, now);
      to = from;
      from = noon_before(from - 1);  // also right over a change to or from summer time
    }
    // The largest font in which the times of every day fit, both in the row's height and side by side.
    Font face = Font::BODY;
    for (Font f : {Font::TITLE, Font::BODY_LARGE}) {
      bool fits = ui::line_height(f) * 5 <= step_ * 2;
      for (const Day &d : days_) fits = fits && row_width(d, f, 0) <= track_w_;
      if (fits) {
        face = f;
        break;
      }
    }
    // Where a day has more than fits side by side, every day writes the end under the start, if the rows are high enough.
    bool stacked = false;
    for (const Day &d : days_) stacked = stacked || row_width(d, face, 1) > track_w_;
    stacked = stacked && 2 * ui::line_height(face) + ui::px(6) <= step_;
    for (Day &d : days_) paint(d, face, stacked);
  }

  void on_theme() override {
    for (auto *l : hours_) ui::set_color(l, theme::MUTED);
    for (Day &d : days_) {
      ui::set_color(d.label, theme::MUTED);
      ui::set_color(d.total, theme::INK);
      ui::set_fill(d.track, tessera::Tone::NORMAL, theme::TRACK);
      for (auto *bar : d.bars) ui::set_fill(bar, tessera::Tone::NORMAL, theme::MARK_PURPLE);
      for (auto *times : d.times) ui::set_color(times, theme::INK);
      for (auto *end : d.ends) ui::set_color(end, theme::INK);
    }
  }

 private:
  static constexpr int DAYS = 7, BARS = 6;
  // A sleep's part in a row, in pixels, and its times; no times where most of the sleep is in the row beside it.
  struct Part {
    int x, w;
    uint32_t start, end;
    bool named;
  };
  struct Day {
    lv_obj_t *label{}, *track{}, *total{}, *bars[BARS]{}, *times[BARS]{}, *ends[BARS]{};
    Part parts[BARS];
    int y = 0, used = 0;
  };

  // The sleeps of a day, from left to right.
  void find(Day &d, uint32_t from, uint32_t to, uint32_t now) {
    const std::string date = tessera::date_text(from);  // "Mon 28 Dec" without its month
    ui::set_text(d.label, date.substr(0, date.rfind(' ')));
    uint32_t total = 0;
    d.used = 0;
    for (const Sleep &s : sleeps_) {
      const uint32_t end = s.end ? s.end : now, a = std::max(s.start, from), b = std::min(end, to);
      if (b <= a) continue;
      total += b - a;
      if (d.used == BARS) continue;
      const uint32_t before = since(s.start, from), after = since(to, end);
      Part &p = d.parts[d.used++];
      p.x = static_cast<int>(static_cast<uint64_t>(a - from) * track_w_ / (to - from));
      p.w = std::max(2, static_cast<int>(static_cast<uint64_t>(b - a) * track_w_ / (to - from)));
      p.start = s.start;
      p.end = s.end;
      p.named = b - a >= before && b - a > after;
    }
    std::reverse(d.parts, d.parts + d.used);
    ui::set_text(d.total, total ? short_length(total) : "-");
  }

  // "19:42 - 06:55"; closer together in form 1; only when it began in form 2, for a row with more than fits.
  std::string times(const Part &p, int form) const {
    const std::string start = tessera::clock_text(p.start);
    if (form == 2) return start;
    return start + (form ? "-" : " - ") + end_text(p);
  }

  std::string end_text(const Part &p) const { return p.end ? tessera::clock_text(p.end) : std::string(plugin_->text("now")); }

  static int between() { return ui::px(ui::large() ? 12 : 6); }

  int row_width(const Day &d, Font face, int form) const {
    int all = 0;
    for (int i = 0; i < d.used; ++i)
      if (d.parts[i].named) all += ui::text_width(times(d.parts[i], form), face) + 2 + (all ? between() : 0);
    return all;
  }

  void paint(Day &d, Font face, bool stacked) {
    const int line = ui::line_height(face), space = std::max(1, step_ / (stacked ? 14 : 8));
    const int bar_h = std::max(ui::px(4), step_ - line * (stacked ? 2 : 1) - space - 1);
    lv_obj_set_size(d.track, track_w_, bar_h);
    lv_obj_set_pos(d.track, track_x_, d.y);
    int form = stacked ? 2 : 0;
    while (form < 2 && row_width(d, face, form) > track_w_) ++form;
    // Each time under the middle of its bar, moved aside where two would touch: first to the right, then back.
    int x[BARS]{}, w[BARS]{}, edge = 0;
    for (int i = 0; i < d.used; ++i) {
      const Part &p = d.parts[i];
      if (!p.named) continue;
      w[i] = std::max(ui::text_width(times(p, form), face), stacked ? ui::text_width(end_text(p), face) : 0) + 2;
      x[i] = std::max(edge, p.x + (p.w - w[i]) / 2);
      edge = x[i] + w[i] + between();
    }
    edge = track_w_;
    for (int i = d.used - 1; i >= 0; --i) {
      if (!d.parts[i].named) continue;
      x[i] = std::max(0, std::min(x[i], edge - w[i]));
      edge = x[i] - between();
    }
    for (int i = 0; i < BARS; ++i) {
      const bool shown = i < d.used, named = shown && d.parts[i].named;
      if (shown) {
        lv_obj_set_pos(d.bars[i], track_x_ + d.parts[i].x, d.y);
        lv_obj_set_size(d.bars[i], d.parts[i].w, bar_h);
        lv_obj_remove_flag(d.bars[i], LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_add_flag(d.bars[i], LV_OBJ_FLAG_HIDDEN);
      }
      ui::set_font(d.times[i], face);
      if (named) {
        lv_obj_set_pos(d.times[i], track_x_ + x[i], d.y + bar_h + 1);
        lv_obj_set_width(d.times[i], w[i]);
      }
      ui::set_text(d.times[i], named ? times(d.parts[i], form) : "");
      ui::set_font(d.ends[i], face);
      if (named) {
        lv_obj_set_pos(d.ends[i], track_x_ + x[i], d.y + bar_h + 1 + line);
        lv_obj_set_width(d.ends[i], w[i]);
      }
      ui::set_text(d.ends[i], named && stacked ? end_text(d.parts[i]) : "");
    }
  }

  const SleepLog *plugin_;
  Sleeps sleeps_;
  uint32_t minute_ = 0;
  Font words_ = Font::BODY;
  int width_ = 0, top_ = 0, step_ = 0, track_x_ = 0, track_w_ = 0;
  lv_obj_t *hours_[3]{};
  Day days_[DAYS];
};

void SleepLog::setup() {
  add_tile("log", [this]() { return new LogTile(this); });
  add_card("week", [this]() { return new WeekCard(this); }, true);
}

}  // namespace esphome::sleep_log
