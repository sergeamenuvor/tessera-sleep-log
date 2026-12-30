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

// The full hour, such as 12 for noon, at or before a moment, on the screen's own clock.
static uint32_t hour_before(uint32_t at, int hour) {
  const tessera::LocalTime t = tessera::local_time(at);
  const int32_t past = (t.hour - hour) * 3600 + t.minute * 60 + t.second;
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
    // The status; the numbers beside it on a wide tile, else under it; a line of the last 24 hours; then the last sleeps.
    const bool wide = c.columns >= 2;
    const int line = ui::line_height(Font::BODY), bar = ui::px(ui::large() ? 12 : 6), space = ui::px(ui::large() ? 12 : 5);
    head_w_ = wide ? width_ * 2 / 5 : width_;
    int rest = height_ - block, stats = 0, rows = 0;
    const bool lined = rest >= bar + space;
    if (lined) rest -= bar + space;
    if (!wide) {
      stats = std::clamp((rest - space + row_ - line) / row_, 0, 3);
      if (stats) rest -= space + stats * row_;
    }
    rows = std::max(0, (rest - space + row_ - line) / row_);
    if (!wide && rows < 2) rows = 0;
    count_ = std::clamp(rows, 0, MAX_ROWS);
    rows_w_ = width_;
    // What is left over goes to the status.
    const int under = (lined ? bar + space : 0) + (!wide && stats ? space + stats * row_ - (row_ - line) : 0) +
                      (count_ ? space + count_ * row_ - (row_ - line) : 0);
    head_h_ = std::min(height_ - under, block * 3 / 2);
    int y = head_h_;
    if (lined) {
      y += space;
      track_ = ui::block(c.parent, theme::TRACK);
      lv_obj_set_style_pad_all(track_, 0, 0);
      lv_obj_set_size(track_, width_, bar);
      lv_obj_set_pos(track_, 0, y);
      for (auto &part : parts_) {
        part = ui::block(track_, theme::MARK_PURPLE);
        lv_obj_set_height(part, bar);
        lv_obj_add_flag(part, LV_OBJ_FLAG_HIDDEN);
      }
      y += bar;
    }
    int stat_x = 0, stat_y = y + space, stat_step = row_;
    if (wide) {
      stats = std::clamp(head_h_ / line, 0, 3);
      stat_x = head_w_ + ui::px(ui::large() ? 20 : 8);
      stat_step = std::min(row_ + ui::px(6), head_h_ / std::max(1, stats));
      stat_y = (head_h_ - (stats - 1) * stat_step - line) / 2;
    } else if (stats) {
      y += space + stats * row_ - (row_ - line);
    }
    stat_count_ = stats;
    stat_x_ = stat_x;
    for (int i = 0; i < stats; ++i) {
      stats_[i].name = ui::label(c.parent, Font::BODY, theme::MUTED);
      stats_[i].value = ui::label(c.parent, Font::BODY, theme::INK);
      stats_[i].y = stat_y + i * stat_step;
    }
    const int x = 0;
    y += space;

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
    numbers(now);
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
    for (int i = 0; i < stat_count_; ++i) {
      ui::set_color(stats_[i].name, theme::MUTED);
      ui::set_color(stats_[i].value, theme::INK);
    }
    if (track_) {
      ui::set_fill(track_, tessera::Tone::NORMAL, theme::TRACK);
      for (auto *part : parts_) ui::set_fill(part, tessera::Tone::NORMAL, theme::MARK_PURPLE);
    }
    on_tick(tessera::epoch());
  }

  void on_tap() override {
    if (chosen_) tessera::open_card(plugin_->plugin_id(), "week", entity_, tile_);
  }

 private:
  static constexpr int MAX_ROWS = 10, PARTS = 8;
  struct Row {
    lv_obj_t *day{}, *times{}, *length{};
    int x = 0, y = 0;
  };

  struct Stat {
    lv_obj_t *name{}, *value{};
    int y = 0;
  };

  // Last night, today's naps and the last 24 hours, and the line of those hours. A day goes from 6 to 6: a sleep that
  // began before 18:00 is a nap, a later one is the night's.
  void numbers(uint32_t now) {
    const bool shown = known_ && now && !sleeps_.empty();
    const uint32_t six = hour_before(now, 6);
    uint32_t night = 0, naps = 0, last = 0;
    int count = 0, used = 0;
    if (shown)
      for (const Sleep &s : sleeps_) {
        const uint32_t end = s.end ? s.end : now, slept = since(s.start, end);
        if (s.start >= six && s.start < six + DAY / 2) {
          naps += slept;
          ++count;
        } else if (s.start < six && s.start >= six - DAY / 2) {
          night += slept;
        }
        const uint32_t from = std::max(s.start, now - DAY);
        if (end <= from) continue;
        last += end - from;
        if (!track_ || used == PARTS) continue;
        lv_obj_set_x(parts_[used], static_cast<int>(static_cast<uint64_t>(from - (now - DAY)) * width_ / DAY));
        lv_obj_set_width(parts_[used], std::max(2, static_cast<int>(static_cast<uint64_t>(end - from) * width_ / DAY)));
        lv_obj_remove_flag(parts_[used++], LV_OBJ_FLAG_HIDDEN);
      }
    if (track_)
      for (; used < PARTS; ++used) lv_obj_add_flag(parts_[used], LV_OBJ_FLAG_HIDDEN);
    const char *names[3] = {plugin_->text("night"), plugin_->text("naps"), plugin_->text("last24")};
    const uint32_t values[3] = {night, naps, last};
    const int room = width_ - stat_x_;
    auto value = [&](int i, bool brief) {
      if (!values[i]) return std::string("-");
      const std::string took = brief ? short_length(values[i]) : length_text(plugin_, values[i]);
      return i == 1 ? std::to_string(count) + " · " + took : took;
    };
    bool brief = false;
    for (int i = 0; i < stat_count_; ++i)
      brief = brief || ui::text_width(names[i], Font::BODY) + ui::text_width(value(i, false), Font::BODY) + ui::px(10) > room;
    for (int i = 0; i < stat_count_; ++i) {
      const std::string text = shown ? value(i, brief) : "";
      const int w = shown ? ui::text_width(text, Font::BODY) + 2 : 0;
      place(stats_[i].name, shown ? names[i] : "", stat_x_, stats_[i].y, room - w - ui::px(4));
      place(stats_[i].value, text, width_ - w, stats_[i].y, w);
    }
  }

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
  int stat_count_ = 0, stat_x_ = 0;
  lv_obj_t *dot_{}, *name_{}, *big_{}, *under_{}, *track_{}, *parts_[PARTS]{};
  Stat stats_[3];
  Row rows_[MAX_ROWS];
};

// ---- The card: the last 7 days over the whole glass, a row from midnight to midnight, each sleep a bar with its times ----
class WeekCard : public tessera::Card {
 public:
  explicit WeekCard(const SleepLog *plugin) : plugin_(plugin) {}

  void open(const tessera::CardContext &c) override {
    width_ = c.width;
    const int line = ui::line_height(Font::BODY);
    top_ = line + ui::px(ui::large() ? 8 : 3);
    const int foot = line + ui::px(ui::large() ? 10 : 2);
    step_ = (c.height - top_ - foot) / DAYS;
    words_ = step_ >= 3 * ui::line_height(Font::BODY_LARGE) ? Font::BODY_LARGE : Font::BODY;
    const int gap = ui::px(ui::large() ? 14 : 6), high = ui::line_height(words_);
    const int day_w = ui::text_width("Wed 28", words_) + 2, total_w = ui::text_width("00:00", words_) + 2;
    track_x_ = day_w + gap;
    track_w_ = width_ - track_x_ - total_w - gap;
    for (auto &hour : hours_) {
      hour = ui::label(c.parent, Font::BODY, theme::MUTED);
      lv_obj_set_y(hour, 0);
    }
    for (auto &thin : lines_) {
      thin = ui::block(c.parent, theme::MUTED);
      lv_obj_set_style_radius(thin, 0, 0);
      lv_obj_set_style_opa(thin, LV_OPA_40, 0);
      lv_obj_set_size(thin, 1, step_ * DAYS + ui::px(2));
      lv_obj_set_pos(thin, track_x_, top_ - ui::px(2));
      lv_obj_add_flag(thin, LV_OBJ_FLAG_HIDDEN);
    }
    // The legend at the foot: the colours, and what the number at the right is.
    const int y = c.height - line, box = line * 2 / 3;
    int x = track_x_;
    for (int i = 0; i < 2; ++i) {
      keys_[i] = ui::block(c.parent, i ? theme::TRACK : theme::MARK_PURPLE);
      lv_obj_set_size(keys_[i], box, box);
      lv_obj_set_style_radius(keys_[i], box / 4, 0);
      lv_obj_set_pos(keys_[i], x, y + (line - box) / 2);
      x += box + ui::px(ui::large() ? 6 : 4);
      x += legend(c.parent, i, plugin_->text(i ? "awake" : "asleep"), x, y) + ui::px(ui::large() ? 18 : 10);
    }
    const std::string total = plugin_->text("total");
    legend(c.parent, 2, total, width_ - ui::text_width(total, Font::BODY) - 2, y);
    for (int i = 0; i < DAYS; ++i) {
      const int y = top_ + i * step_;
      Day &d = days_[i];
      d.y = y;
      d.label = ui::label(c.parent, words_, theme::MUTED);
      lv_obj_set_width(d.label, day_w);
      lv_obj_set_pos(d.label, 0, y + (step_ - high) / 2);
      d.track = ui::block(c.parent, theme::TRACK);
      lv_obj_set_style_pad_all(d.track, 0, 0);
      for (int n = 0; n < BARS; ++n) {
        d.bars[n] = ui::block(d.track, theme::MARK_PURPLE);
        lv_obj_add_flag(d.bars[n], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_pad_all(d.bars[n], 0, 0);
        for (lv_obj_t **l : {&d.times[n], &d.ends[n]}) {
          *l = ui::label(d.bars[n], Font::BODY, theme::INK);
          lv_obj_set_style_text_align(*l, LV_TEXT_ALIGN_CENTER, 0);
          lv_obj_set_style_text_color(*l, lv_color_white(), 0);
        }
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
    uint32_t from = hour_before(now, 0), to = from + DAY;
    hours(from);
    for (Day &d : days_) {
      find(d, from, to, now);
      to = from;
      from = hour_before(from - 1, 0);  // also right over a change to or from summer time
    }
    for (Day &d : days_) paint(d);
  }

  void on_theme() override {
    for (auto *l : hours_) ui::set_color(l, theme::MUTED);
    for (auto *l : legend_) ui::set_color(l, theme::MUTED);
    for (auto *l : lines_) ui::set_fill(l, tessera::Tone::NORMAL, theme::MUTED);
    for (int i = 0; i < 2; ++i) ui::set_fill(keys_[i], tessera::Tone::NORMAL, i ? theme::TRACK : theme::MARK_PURPLE);
    for (Day &d : days_) {
      ui::set_color(d.label, theme::MUTED);
      ui::set_color(d.total, theme::INK);
      ui::set_fill(d.track, tessera::Tone::NORMAL, theme::TRACK);
      for (auto *bar : d.bars) ui::set_fill(bar, tessera::Tone::NORMAL, theme::MARK_PURPLE);
    }
  }

 private:
  static constexpr int DAYS = 7, BARS = 6;
  // A sleep's part in a row, in pixels, and its times; a night cut at midnight has only the time of this day.
  struct Part {
    int x, w;
    uint32_t start, end;
    bool begins, ends;
  };
  struct Day {
    lv_obj_t *label{}, *track{}, *total{}, *bars[BARS]{}, *times[BARS]{}, *ends[BARS]{};
    Part parts[BARS];
    int y = 0, used = 0;
  };

  // The hours over the rows, noon in the middle: every second hour, as "02:00" or "02" where that is too wide, else
  // fewer. A thin line goes down from each.
  void hours(uint32_t midnight) {
    auto word = [&](int hour, bool brief) {
      const std::string words = tessera::clock_text(midnight + hour * 3600);
      return brief && words.size() == 5 ? words.substr(0, 2) : words;
    };
    struct Form {
      int step;
      bool brief;
    };
    Form form{6, false};
    for (const Form &f : {Form{2, false}, Form{2, true}, Form{3, false}, Form{3, true}, Form{4, false}, Form{6, false}})
      if (ui::text_width(word(12, f.brief), Font::BODY) + ui::px(ui::large() ? 8 : 5) <= track_w_ * f.step / 24) {
        form = f;
        break;
      }
    for (int i = 0; i < HOURS; ++i) {
      const int hour = i * form.step;
      const bool shown = hour <= 24;
      const std::string words = shown ? word(hour, form.brief) : "";
      const int w = ui::text_width(words, Font::BODY) + 2, x = track_x_ + track_w_ * hour / 24;
      ui::set_text(hours_[i], words);
      if (!shown) {
        lv_obj_add_flag(lines_[i], LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      lv_obj_set_width(hours_[i], w);
      lv_obj_set_x(hours_[i], x - w / 2);
      lv_obj_set_x(lines_[i], std::min(x, track_x_ + track_w_ - 1));
      lv_obj_remove_flag(lines_[i], LV_OBJ_FLAG_HIDDEN);
    }
  }

  // A word of the legend; gives its width.
  int legend(lv_obj_t *parent, int i, const std::string &words, int x, int y) {
    const int w = ui::text_width(words, Font::BODY) + 2;
    legend_[i] = ui::label(parent, Font::BODY, theme::MUTED);
    lv_obj_set_width(legend_[i], w);
    lv_obj_set_pos(legend_[i], x, y);
    ui::set_text(legend_[i], words);
    return w;
  }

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
      Part &p = d.parts[d.used++];
      p.x = static_cast<int>(static_cast<uint64_t>(a - from) * track_w_ / (to - from));
      p.w = std::max(2, static_cast<int>(static_cast<uint64_t>(b - a) * track_w_ / (to - from)));
      p.start = s.start;
      p.end = s.end;
      p.begins = s.start >= from;
      p.ends = end <= to;
    }
    std::reverse(d.parts, d.parts + d.used);
    ui::set_text(d.total, total ? short_length(total) : "-");
  }

  std::string end_text(const Part &p) const { return p.end ? tessera::clock_text(p.end) : std::string(plugin_->text("now")); }

  // "12:30 - 14:20", or the one time there is: a night cut at midnight has its start or its end.
  static std::string one_line(const std::string &start, const std::string &end) {
    return start.empty() ? end : end.empty() ? start : start + " - " + end;
  }

  // Each sleep a bar with its times inside: side by side where they fit, else the end under the start. A bar too short
  // for its times is drawn as wide as they need, and moves aside where two would touch.
  void paint(Day &d) {
    // Two thirds of the row, and at least two lines of times where the row has them.
    const int least = 2 * ui::line_height(Font::BODY) + 2, most = step_ - 2;
    const int bar_h = std::min(most, std::max(step_ * 2 / 3, least <= most ? least : ui::line_height(Font::BODY) + 2));
    int room = ui::px(ui::large() ? 5 : 2), gap = ui::px(ui::large() ? 4 : 2);
    lv_obj_set_size(d.track, track_w_, bar_h);
    lv_obj_set_pos(d.track, track_x_, d.y + (step_ - bar_h) / 2);
    Font face = Font::BODY;
    for (Font f : {Font::TITLE, Font::BODY_LARGE})
      if (2 * ui::line_height(f) + ui::px(8) <= bar_h && track_w_ >= 16 * ui::text_width("00:00", f)) {
        face = f;
        break;
      }
    const int line = ui::line_height(face);
    const bool two = 2 * line <= bar_h;
    // A night's start stands at the left end of its evening, its end at the right end of its morning.
    int side = ui::px(ui::large() ? 10 : 5);
    int x[BARS]{}, w[BARS]{}, needs[BARS]{}, all = 0;
    bool stacked[BARS]{};
    std::string starts[BARS], ends[BARS];
    // Where a day has more than fits, the times stand closer; in rows of one line its naps then only say when they began.
    for (bool tight : {false, true}) {
      const bool brief = tight && !two;
      if (tight) room = side = gap = 2;
      all = 0;
      for (int i = 0; i < d.used; ++i) {
        const Part &p = d.parts[i];
        const bool nap = p.begins && p.ends;
        starts[i] = p.begins ? tessera::clock_text(p.start) : "";
        ends[i] = p.ends && !(brief && nap) ? end_text(p) : "";
        w[i] = p.w;
        needs[i] = 2;
        if (nap || p.begins || p.ends) {
          stacked[i] = two && nap && ui::text_width(starts[i] + " - " + ends[i], face) + 2 * room > p.w;
          const int need = stacked[i] ? std::max(ui::text_width(starts[i], face), ui::text_width(ends[i], face))
                                      : ui::text_width(one_line(starts[i], ends[i]), face);
          needs[i] = need + 2 * (nap ? room : side);
          w[i] = std::max(p.w, needs[i]);
        }
        all += w[i] + (i ? gap : 0);
      }
      if (all <= track_w_) break;
    }
    // What is still too much comes off the long bars, down to what their times need.
    for (int i = 0; i < d.used && all > track_w_; ++i) {
      const int off = std::min(all - track_w_, w[i] - needs[i]);
      w[i] -= off;
      all -= off;
    }
    int edge = 0;
    for (int i = 0; i < d.used; ++i) {
      x[i] = std::max(edge, d.parts[i].x + (d.parts[i].w - w[i]) / 2);
      edge = x[i] + w[i] + gap;
    }
    edge = track_w_;
    for (int i = d.used - 1; i >= 0; --i) {
      x[i] = std::max(0, std::min(x[i], edge - w[i]));
      edge = x[i] - gap;
    }
    for (int i = 0; i < BARS; ++i) {
      if (i >= d.used) {
        lv_obj_add_flag(d.bars[i], LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      const Part &p = d.parts[i];
      const int bar_w = std::max(2, w[i]);
      lv_obj_set_pos(d.bars[i], x[i], 0);
      lv_obj_set_size(d.bars[i], bar_w, bar_h);
      lv_obj_remove_flag(d.bars[i], LV_OBJ_FLAG_HIDDEN);
      const int top = (bar_h - line * (stacked[i] ? 2 : 1)) / 2;
      for (lv_obj_t *l : {d.times[i], d.ends[i]}) {
        ui::set_font(l, face);
        const bool cut = p.begins != p.ends;
        lv_obj_set_style_text_align(l, !cut ? LV_TEXT_ALIGN_CENTER : p.begins ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_width(l, cut ? std::max(1, bar_w - 2 * side) : bar_w);
        lv_obj_set_pos(l, cut ? side : 0, l == d.times[i] ? top : top + line);
      }
      ui::set_text(d.times[i], stacked[i] ? starts[i] : one_line(starts[i], ends[i]));
      ui::set_text(d.ends[i], stacked[i] ? ends[i] : "");
    }
  }

  const SleepLog *plugin_;
  Sleeps sleeps_;
  uint32_t minute_ = 0;
  Font words_ = Font::BODY;
  int width_ = 0, top_ = 0, step_ = 0, track_x_ = 0, track_w_ = 0;
  static constexpr int HOURS = 13;
  lv_obj_t *hours_[HOURS]{}, *lines_[HOURS]{}, *keys_[2]{}, *legend_[3]{};
  Day days_[DAYS];
};

void SleepLog::setup() {
  add_tile("log", [this]() { return new LogTile(this); });
  add_card("week", [this]() { return new WeekCard(this); }, true);
}

}  // namespace esphome::sleep_log
