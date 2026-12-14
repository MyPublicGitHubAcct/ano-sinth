// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "editor_layout.hpp"

#include "parameter_table.hpp"
#include "session_layout.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace brutalis::layout
{

bool shows(const Need& need, const View& view) noexcept
{
    const bool part = need.part < 0 || need.part == view.part;
    const bool page = need.page < 0 || need.page == view.page;
    const bool step = need.stepPage < 0 || need.stepPage == view.stepPage;
    return part && page && step;
}

int clicksFromHome(const Need& need) noexcept
{
    const View home;
    int n = 0;
    n += (need.part >= 0 && need.part != home.part) ? 1 : 0;
    n += (need.page >= 0 && need.page != home.page) ? 1 : 0;
    n += (need.stepPage >= 0 && need.stepPage != home.stepPage) ? 1 : 0;
    return n;
}

const Place* find(const Layout& layout, std::string_view id)
{
    const auto at = std::ranges::find_if(layout.places, [&](const Place& p) { return p.id == id; });
    return at == layout.places.end() ? nullptr : &*at;
}

namespace
{

// The metrics (design pixels at 100 %), as stage 1 measured them. A knob's
// dial is min(width, height - 32), so 46 x 64 gives a 32 px dial.
constexpr int margin = 6;
constexpr int gap = 6;
constexpr int inner = 4;
constexpr int pad = 6;
constexpr int titleH = 22;
constexpr int headerH = 32;
constexpr int tabH = 22;
constexpr int keysH = 64;
constexpr int knobW = 46;
constexpr int knobH = 64;
constexpr int stepW = 60;
constexpr int stepH = 44;
constexpr int menuW = 92;
constexpr int menuH = 44;
constexpr int narrowMenuW = 72; ///< a choice of two (Slope, Mode)
constexpr int toggleW = 64;
constexpr int toggleH = 22;
constexpr int browserLineW = 440; ///< docs/gui/browser.md, table 2: a 40-character name beside "512: "
constexpr int miniSide = 28;      ///< a dial alone (a slot's amount)
constexpr int slotMenuW = 94;
constexpr int slotMenuH = 26;
constexpr int slotW = slotMenuW + 2 + miniSide;
constexpr int stepColumnW = 56;
constexpr int tabW = 118;
constexpr int tabLeading = 20;
constexpr int readoutW = 82;

/// A part's band: a menu row, a knob row.
constexpr int partH = titleH + menuH + inner + knobH + pad;
/// A modulation panel: the source's knobs, then its two slots.
constexpr int modH = titleH + knobH + inner + miniSide + pad;
/// The arpeggiator's content: a hold row, a transpose row, a velocity row.
constexpr int arpH = toggleH + 2 + stepH + inner + stepH + 2;

const Need any{};

class Builder
{
public:
    void panel(const juce::String& title, juce::Rectangle<int> b, Need n)
    {
        a.panels.push_back({.title = title, .need = n, .bounds = b});
    }

    void put(std::string id, juce::Rectangle<int> b, Need n, const juce::String& caption)
    {
        a.places.push_back({.id = std::move(id), .need = n, .bounds = b, .caption = caption});
    }

    /// A place drawn in its compact form, with no caption.
    void compact(std::string id, juce::Rectangle<int> b, Need n)
    {
        a.places.push_back({.id = std::move(id), .need = n, .bounds = b, .compact = true});
    }

    /// An on box over its tab's room.
    void overlay(std::string id, juce::Rectangle<int> b)
    {
        a.places.push_back({.id = std::move(id), .need = any, .bounds = b, .overlay = true});
    }

    /// A row placed by its kind at x, in a row of knob height from y; returns
    /// the x after it.
    int row(std::string_view id, int x, int y, Need n, const juce::String& caption)
    {
        const auto index = rowIndex(id).value_or(0);
        const auto& r = parameterTable().rows[index];
        juce::Rectangle<int> b;
        switch (r.kind)
        {
        case Kind::continuous:
            b = {x, y, knobW, knobH};
            break;
        case Kind::toggle:
            b = {x, y + ((knobH - toggleH) / 2), toggleW, toggleH};
            break;
        case Kind::stepped:
            b = {x, y + ((knobH - stepH) / 2), stepW, stepH};
            break;
        case Kind::choice:
            b = {x, y + ((knobH - menuH) / 2), r.labels.size() <= 2 ? narrowMenuW : menuW, menuH};
            break;
        }
        put(std::string(id), b, n, caption);
        return b.getRight() + inner;
    }

    Layout a;
};

std::string join(std::string_view prefix, std::string_view suffix)
{
    std::string s(prefix);
    s += '.';
    s += suffix;
    return s;
}

std::string_view partLetter(int part)
{
    return part == 0 ? "a" : "b";
}

int oscPanel(Builder& b, int slot, int x, int y, Need n)
{
    const auto prefix = detail::slotIds.at(static_cast<std::size_t>(slot));
    const auto title = juce::String(std::string(detail::slotNames.at(static_cast<std::size_t>(slot))));
    constexpr int w = (2 * pad) + (6 * knobW) + (5 * inner);
    b.panel(title, {x, y, w, partH}, n);
    const int right = x + w - pad;
    b.put(join(prefix, "invert"), {right - toggleW, y, toggleW, toggleH}, n, "Invert");
    b.put(join(prefix, "retrig"), {right - (2 * toggleW) - inner, y, toggleW, toggleH}, n, "Retrig");
    const int top = y + titleH;
    int cx = x + pad;
    b.put(join(prefix, "wave"), {cx, top, menuW, menuH}, n, "Wave");
    cx += menuW + inner;
    for (const auto& [suffix, caption] : std::array{
             std::pair{"voices", "Voices"},
             std::pair{"octave", "Octave"},
             std::pair{"note", "Note"},
         })
    {
        b.put(join(prefix, suffix), {cx, top, stepW, stepH}, n, caption);
        cx += stepW + inner;
    }
    cx = x + pad;
    const int knobs = top + menuH + inner;
    for (const auto& [suffix, caption] : std::array{
             std::pair{"fine", "Fine"},
             std::pair{"volume", "Volume"},
             std::pair{"pan", "Pan"},
             std::pair{"detune", "Detune"},
             std::pair{"stereo", "Stereo"},
             std::pair{"phase", "Phase"},
         })
    {
        cx = b.row(join(prefix, suffix), cx, knobs, n, caption);
    }
    return w;
}

int filterPanel(Builder& b, int part, int x, int y, Need n)
{
    const auto prefix = join("filter", partLetter(part));
    constexpr int w = (2 * pad) + (3 * knobW) + (3 * inner) + narrowMenuW;
    b.panel(part == 0 ? "Filter A" : "Filter B", {x, y, w, partH}, n);
    const int top = y + titleH;
    b.put(join(prefix, "input"), {x + pad, top, menuW, menuH}, n, "Input");
    b.put(join(prefix, "type"), {x + pad + menuW + inner, top, menuW, menuH}, n, "Type");
    int cx = x + pad;
    const int knobs = top + menuH + inner;
    cx = b.row(join(prefix, "cutoff"), cx, knobs, n, "Cutoff");
    cx = b.row(join(prefix, "resonance"), cx, knobs, n, "Reso");
    cx = b.row(join(prefix, "drive"), cx, knobs, n, "Drive");
    (void)b.row(join(prefix, "slope"), cx, knobs, n, "Slope");
    return w;
}

int ampPanel(Builder& b, int part, int x, int y, Need n)
{
    const auto prefix = join("amp_env", partLetter(part));
    constexpr int w = (2 * pad) + (4 * knobW) + (3 * inner);
    b.panel(part == 0 ? "Amp Env A" : "Amp Env B", {x, y, w, partH}, n);
    const int top = y + titleH;
    if (part == 0)
    {
        // The link joins both parts' envelopes: shown with either part.
        b.put(std::string(session::linkName), {x + pad, top + ((menuH - toggleH) / 2), 92, toggleH}, any, "Link A/B");
    }
    int cx = x + pad;
    const int knobs = top + menuH + inner;
    for (const auto& [suffix, caption] : std::array{
             std::pair{"attack", "Attack"},
             std::pair{"decay", "Decay"},
             std::pair{"sustain", "Sustain"},
             std::pair{"release", "Release"},
         })
    {
        cx = b.row(join(prefix, suffix), cx, knobs, n, caption);
    }
    return w;
}

/// A part's band: its two oscillators, its filter and its amp envelope.
int partBand(Builder& b, int part, int x, int y, Need n)
{
    int cx = x;
    cx += oscPanel(b, part * 2, cx, y, n) + gap;
    cx += oscPanel(b, (part * 2) + 1, cx, y, n) + gap;
    cx += filterPanel(b, part, cx, y, n) + gap;
    cx += ampPanel(b, part, cx, y, n);
    return cx - x;
}

constexpr int filterControlW = (2 * pad) + (3 * knobW) + (2 * inner);

int filterControlPanel(Builder& b, int x, int y)
{
    b.panel("Filter Control", {x, y, filterControlW, partH}, any);
    const int top = y + titleH;
    b.put("filter_control.warm_drive", {x + pad, top + ((menuH - toggleH) / 2), 92, toggleH}, any, "Warm Drive");
    int cx = x + pad;
    const int knobs = top + menuH + inner;
    cx = b.row("filter_control.cutoff", cx, knobs, any, "Cutoff");
    cx = b.row("filter_control.resonance", cx, knobs, any, "Reso");
    (void)b.row("filter_control.keytrack", cx, knobs, any, "Keytrack");
    return filterControlW;
}

constexpr int voiceW = (2 * pad) + (2 * stepW) + inner + 22;

/// Polyphony, the bend range, portamento and its mode; Mono Legato in the
/// title.
void voicePanel(Builder& b, int x, int y, int h)
{
    b.panel("Voice", {x, y, voiceW, h}, any);
    b.put("voice.mono_legato", {x + voiceW - pad - toggleW, y, toggleW, toggleH}, any, "Legato");
    const int top = y + titleH;
    b.put("voice.polyphony", {x + pad, top, stepW, stepH}, any, "Polyphony");
    b.put("voice.bend_range", {x + pad + stepW + inner, top, stepW, stepH}, any, "Bend");
    const int knobs = top + menuH + inner;
    const int cx = b.row("voice.portamento", x + pad, knobs, any, "Glide");
    (void)b.row("voice.portamento_mode", cx, knobs, any, "Mode");
}

/// The eight sources' slot pairs, in the slots' order (the amounts' rows:
/// mod.<key>.amount_1 and _2 feed slots 2k and 2k + 1).
constexpr std::array<std::string_view, 8> slotKeys{
    "mod_env_1", "mod_env_2", "lfo_1", "lfo_2", "misc_1a", "misc_1b", "misc_2a", "misc_2b",
};

/// A source's two slots: a destination box and its amount's dial each.
void slots(Builder& b, std::size_t source, int x, int y)
{
    for (std::size_t s = 0; s < 2; ++s)
    {
        const int sx = x + (static_cast<int>(s) * (slotW + inner));
        b.compact(session::destinationName((source * 2) + s), {sx, y, slotMenuW, slotMenuH}, any);
        b.compact(join(join("mod", slotKeys.at(source)), s == 0 ? "amount_1" : "amount_2"),
                  {sx + slotMenuW + 2, y - 1, miniSide, miniSide}, any);
    }
}

constexpr int modW = (2 * pad) + (2 * slotW) + inner;

int modEnvPanel(Builder& b, int k, int x, int y)
{
    const auto prefix = k == 0 ? std::string_view("mod_env.1") : std::string_view("mod_env.2");
    b.panel(k == 0 ? "Mod Env 1" : "Mod Env 2", {x, y, modW, modH}, any);
    int cx = x + pad;
    const int top = y + titleH;
    for (const auto& [suffix, caption] : std::array{
             std::pair{"attack", "Attack"},
             std::pair{"decay", "Decay"},
             std::pair{"sustain", "Sustain"},
             std::pair{"release", "Release"},
         })
    {
        cx = b.row(join(prefix, suffix), cx, top, any, caption);
    }
    slots(b, static_cast<std::size_t>(k), x + pad, top + knobH + inner);
    return modW;
}

int lfoPanel(Builder& b, int k, int x, int y)
{
    const auto prefix = k == 0 ? std::string_view("lfo.1") : std::string_view("lfo.2");
    b.panel(k == 0 ? "LFO 1" : "LFO 2", {x, y, modW, modH}, any);
    b.put(join(prefix, "free"), {x + modW - pad - toggleW, y, toggleW, toggleH}, any, "Free");
    const int top = y + titleH;
    int cx = b.row(join(prefix, "wave"), x + pad, top, any, "Wave");
    cx = b.row(join(prefix, "rate"), cx, top, any, "Rate");
    cx = b.row(join(prefix, "gain"), cx, top, any, "Gain");
    (void)b.row(join(prefix, "offset"), cx, top, any, "Offset");
    slots(b, 2 + static_cast<std::size_t>(k), x + pad, top + knobH + inner);
    return modW;
}

constexpr int miscW = (2 * pad) + (4 * slotW) + (3 * inner);

/// A misc panel: two sources, each with its two slots below it.
int miscPanel(Builder& b, int k, int x, int y)
{
    b.panel(k == 0 ? "Misc 1" : "Misc 2", {x, y, miscW, modH}, any);
    const int top = y + titleH;
    for (std::size_t s = 0; s < 2; ++s)
    {
        const auto source = (static_cast<std::size_t>(k) * 2) + s;
        const int sx = x + pad + (static_cast<int>(s) * (2 * (slotW + inner)));
        b.put(session::miscSourceName(source), {sx, top + ((knobH - menuH) / 2), 150, menuH}, any,
              s == 0 ? "Source 1" : "Source 2");
        slots(b, 4 + source, sx, top + knobH + inner);
    }
    return miscW;
}

/// The six modulation panels in two rows: the envelopes and LFOs, then the
/// misc panels.
juce::Point<int> modBlock(Builder& b, int x, int y)
{
    int cx = x;
    cx += modEnvPanel(b, 0, cx, y) + gap;
    cx += modEnvPanel(b, 1, cx, y) + gap;
    cx += lfoPanel(b, 0, cx, y) + gap;
    cx += lfoPanel(b, 1, cx, y);
    const int width = cx - x;
    const int y2 = y + modH + gap;
    cx = x;
    cx += miscPanel(b, 0, cx, y2) + gap;
    (void)miscPanel(b, 1, cx, y2);
    return {width, (2 * modH) + gap};
}

/// Mix A, Mix B and Main Volume in a column, the meter and Voices beside.
void mixerColumn(Builder& b, int x, int y, int w, int h)
{
    b.panel("Mixer", {x, y, w, h}, any);
    const int top = y + titleH;
    int cy = top;
    for (const auto& [id, caption] : std::array{
             std::pair{"mix.a", "Mix A"},
             std::pair{"mix.b", "Mix B"},
             std::pair{"main.volume", "Main"},
         })
    {
        (void)b.row(id, x + pad, cy, any, caption);
        cy += knobH + inner;
    }
    const int rx = x + pad + knobW + inner;
    b.put(std::string(meterId), {rx, top, 34, h - titleH - pad}, any, {});
    b.put(std::string(voicesId), {rx + 34, top, readoutW - 34, h - titleH - pad}, any, {});
}

struct EffectRow
{
    std::string_view id;
    const char* caption;
};

struct Effect
{
    const char* name;
    std::string_view on;
    std::vector<EffectRow> rows;
};

std::vector<Effect> effects()
{
    return {
        {
            .name = "Distortion",
            .on = "fx.distortion.on",
            .rows =
                {
                    {.id = "fx.distortion.type", .caption = "Type"},
                    {.id = "fx.distortion.amount", .caption = "Amount"},
                    {.id = "fx.distortion.mix", .caption = "Dry/Wet"},
                },
        },
        {
            .name = "Phaser",
            .on = "fx.phaser.on",
            .rows =
                {
                    {.id = "fx.phaser.center", .caption = "Centre"},
                    {.id = "fx.phaser.spread", .caption = "Spread"},
                    {.id = "fx.phaser.offset", .caption = "L/R Offs"},
                    {.id = "fx.phaser.width", .caption = "Width"},
                    {.id = "fx.phaser.lfo_rate", .caption = "Rate"},
                    {.id = "fx.phaser.lfo_gain", .caption = "Depth"},
                    {.id = "fx.phaser.feedback", .caption = "Feedbk"},
                    {.id = "fx.phaser.mix", .caption = "Dry/Wet"},
                },
        },
        {
            .name = "Chorus",
            .on = "fx.chorus.on",
            .rows =
                {
                    {.id = "fx.chorus.delay", .caption = "Delay"},
                    {.id = "fx.chorus.depth", .caption = "Depth"},
                    {.id = "fx.chorus.rate", .caption = "Rate"},
                    {.id = "fx.chorus.feedback", .caption = "Feedbk"},
                    {.id = "fx.chorus.mode", .caption = "Mode"},
                    {.id = "fx.chorus.width", .caption = "Width"},
                    {.id = "fx.chorus.mix", .caption = "Dry/Wet"},
                },
        },
        {
            .name = "EQ",
            .on = "fx.eq.on",
            .rows =
                {
                    {.id = "fx.eq.bass", .caption = "Bass"},
                    {.id = "fx.eq.bass_freq", .caption = "Freq"},
                    {.id = "fx.eq.treble", .caption = "Treble"},
                    {.id = "fx.eq.treble_freq", .caption = "Freq"},
                    {.id = "fx.eq.mode", .caption = "Mode"},
                },
        },
        {
            .name = "Reverb",
            .on = "fx.reverb.on",
            .rows =
                {
                    {.id = "fx.reverb.size", .caption = "Size"},
                    {.id = "fx.reverb.damp", .caption = "Damp"},
                    {.id = "fx.reverb.predelay", .caption = "PreDly"},
                    {.id = "fx.reverb.width", .caption = "Width"},
                    {.id = "fx.reverb.mix", .caption = "Dry/Wet"},
                },
        },
        {
            .name = "Delay",
            .on = "fx.delay.on",
            .rows =
                {
                    {.id = "fx.delay.time_l", .caption = "Left"},
                    {.id = "fx.delay.time_r", .caption = "Right"},
                    {.id = "fx.delay.feedback", .caption = "Feedbk"},
                    {.id = "fx.delay.ping_pong", .caption = "PingPong"},
                    {.id = "fx.delay.spread", .caption = "Spread"},
                    {.id = "fx.delay.width", .caption = "Width"},
                    {.id = "fx.delay.low_cut", .caption = "Low Cut"},
                    {.id = "fx.delay.high_cut", .caption = "Hi Cut"},
                    {.id = "fx.delay.smear", .caption = "Smear"},
                    {.id = "fx.delay.mix", .caption = "Dry/Wet"},
                },
        },
        {
            .name = "Compressor",
            .on = "fx.comp.on",
            .rows =
                {
                    {.id = "fx.comp.threshold", .caption = "Thresh"},
                    {.id = "fx.comp.ratio", .caption = "Ratio"},
                    {.id = "fx.comp.attack", .caption = "Attack"},
                    {.id = "fx.comp.release", .caption = "Release"},
                },
        },
    };
}

/// An effect's controls in one row from x.
void effectRow(Builder& b, const Effect& e, int x, int y, Need n)
{
    int cx = x;
    for (const auto& r : e.rows)
    {
        cx = b.row(r.id, cx, y, n, r.caption);
    }
}

/// The arpeggiator's controls and its two pages of eight steps, from x, y.
void arpContent(Builder& b, int x, int y, Need n)
{
    int cx = x;
    b.put("arp.mode", {cx, y, menuW, menuH}, n, "Mode");
    b.put("arp.velocity", {cx, y + menuH + inner, menuW, menuH}, n, "Velocity");
    cx += menuW + inner;
    b.put("arp.octave", {cx, y, stepW, stepH}, n, "Octave");
    b.put("arp.wrap", {cx, y + stepH + inner, stepW, stepH}, n, "Wrap");
    cx += stepW + gap;
    cx = b.row("arp.time", cx, y, n, "Time");
    cx = b.row("arp.swing", cx, y, n, "Swing");
    cx = b.row("arp.gate", cx, y, n, "Gate");
    cx += gap - inner;
    b.put(std::string(session::pageName), {cx, y + stepH + inner + 10, 88, 24}, n, "Steps");
    cx += 88 + gap;
    for (int page = 0; page < 2; ++page)
    {
        for (int s = 0; s < 8; ++s)
        {
            const int step = (page * 8) + s + 1;
            const Need need{.part = n.part, .page = n.page, .stepPage = page};
            const int sx = cx + (s * (stepColumnW + inner));
            const auto p = (juce::String("arp.step_") + juce::String(step).paddedLeft('0', 2)).toStdString();
            b.put(join(p, "hold"), {sx, y, stepColumnW, toggleH}, need, "Hold");
            b.put(join(p, "transpose"), {sx, y + toggleH + 2, stepColumnW, stepH}, need, juce::String(step));
            b.put(join(p, "velocity"), {sx, y + toggleH + 2 + stepH + inner, stepColumnW, stepH}, need, {});
        }
    }
}

/// The header: the wordmark, Part select, Solo, Sync, the browser line, the
/// display line and MENU (M1.11 task 5; Size and Keys moved into MENU).
void header(Builder& b, int width)
{
    const int y = margin;
    b.a.wordmark = {margin + 4, margin, 104, headerH};
    int x = margin + 112;
    b.put(std::string(session::partName), {x, y + 4, 80, 24}, any, "Part");
    x += 80 + gap;
    b.put(std::string(session::soloName), {x, y + 5, toggleW, toggleH}, any, "Solo");
    x += toggleW + inner;
    b.put("tempo.sync", {x, y + 5, toggleW, toggleH}, any, "Sync");
    x += toggleW + gap;
    const int right = margin + width;
    const int menuX = right - 56;
    b.put(std::string(menuId), {menuX, y + 4, 56, 24}, any, {});
    b.put(std::string(browserLineId), {x, y + 4, browserLineW, 24}, any, {});
    x += browserLineW + gap;
    b.put(std::string(displayId), {x, y + 2, menuX - gap - x, headerH - 4}, any, {});
}

void keyStrip(Builder& b, int width, int y)
{
    b.put(std::string(bendId), {margin, y, 24, keysH}, any, "Pitch");
    b.put(std::string(modWheelId), {margin + 24 + inner, y, 24, keysH}, any, "Mod");
    const int kx = margin + (2 * (24 + inner)) + inner;
    b.put(std::string(keyboardId), {kx, y, width - (kx - margin), keysH}, any, {});
}

/// A. Part view: Part select shows one part; the Filter Control beside it;
/// the modulation below with the mixer; Voice beside a deck of the
/// arpeggiator and the seven effects; the keyboard.
Layout partView()
{
    Builder b;
    int y = margin + headerH + gap;
    int width = 0;
    for (int part = 0; part < 2; ++part)
    {
        width = partBand(b, part, margin, y, {.part = part, .page = -1, .stepPage = -1});
    }
    (void)filterControlPanel(b, margin + width + gap, y);
    width += gap + filterControlW;
    y += partH + gap;
    const auto mods = modBlock(b, margin, y);
    mixerColumn(b, margin + mods.x + gap, y, width - mods.x - gap, mods.y);
    y += mods.y + gap;

    constexpr int deckH = tabH + inner + arpH + pad;
    voicePanel(b, margin, y, deckH);
    const int dx = margin + voiceW + gap;
    const int dw = width - voiceW - gap;
    b.panel({}, {dx, y, dw, deckH}, any);

    // The deck's tabs: one selector, each tab's on box over its room.
    std::vector<std::pair<juce::String, std::string_view>> pages{{"Arpeggiator", "arp.on"}};
    const auto fx = effects();
    for (const auto& e : fx)
    {
        pages.emplace_back(e.name, e.on);
    }
    const int tx = dx + pad;
    b.put(std::string(session::deckPageName), {tx, y + 1, static_cast<int>(pages.size()) * tabW, tabH}, any, {});
    for (std::size_t i = 0; i < pages.size(); ++i)
    {
        b.a.pages.push_back(pages[i].first);
        b.overlay(std::string(pages[i].second), {tx + (static_cast<int>(i) * tabW) + 2, y + 1, tabLeading - 2, tabH});
    }
    b.a.tabLeading = tabLeading;

    const int cy = y + tabH + inner;
    arpContent(b, tx, cy, {.part = -1, .page = 0, .stepPage = -1});
    for (std::size_t i = 0; i < fx.size(); ++i)
    {
        effectRow(b, fx[i], tx, cy, {.part = -1, .page = static_cast<int>(i) + 1, .stepPage = -1});
    }
    y += deckH + gap;
    header(b, width);
    keyStrip(b, width, y);
    b.a.size = {width + (2 * margin), y + keysH + margin};
    b.a.keysHeight = keysH + gap;
    return b.a;
}

} // namespace

const Layout& editorLayout()
{
    static const Layout layout = partView();
    return layout;
}

} // namespace brutalis::layout
