// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "layout_candidates.hpp"

#include "brutalis_theme.hpp"
#include "menu_keys.hpp"
#include "parameter_table.hpp"
#include "session_layout.hpp"

#include <anoesis/dsp/filters/filter_control.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace brutalis::layout_candidates
{

namespace mod = anoesis::dsp::modulation;

// ---------------------------------------------------------------------------
// The editor's items

namespace
{

/// The eight modulation sources' slot pairs, in the slots' order (the
/// amounts' rows: mod.<key>.amount_1 and _2 feed slots 2k and 2k + 1).
constexpr std::array<std::string_view, 8> slotKeys{
    "mod_env_1", "mod_env_2", "lfo_1", "lfo_2", "misc_1a", "misc_1b", "misc_2a", "misc_2b",
};
constexpr std::array<std::string_view, 8> sourceNames{
    "Mod Env 1", "Mod Env 2", "LFO 1", "LFO 2", "Misc 1A", "Misc 1B", "Misc 2A", "Misc 2B",
};

std::string menuId(std::size_t menu)
{
    if (menu < destinationMenus)
    {
        return session::destinationName(menu);
    }
    return session::miscSourceName(menu - destinationMenus);
}

std::string cellId(EditorCell c)
{
    switch (c)
    {
    case EditorCell::solo:
        return std::string(session::soloName);
    case EditorCell::part:
        return std::string(session::partName);
    case EditorCell::stepPage:
        return std::string(session::pageName);
    case EditorCell::ampLink:
        return std::string(session::linkName);
    case EditorCell::keyboardHidden:
        return std::string(session::keyboardName);
    case EditorCell::scale:
        return std::string(session::scaleName);
    }
    return {};
}

constexpr std::array<std::string_view, 2> readoutIds{"readout.meter", "readout.voices"};
constexpr std::array<std::string_view, 3> keyIds{"keys.keyboard", "keys.bend", "keys.mod"};

} // namespace

std::vector<Item> editorItems()
{
    std::vector<Item> items;
    const auto& rows = parameterTable().rows;
    items.reserve(rows.size() + destinationMenus + miscMenus + editorCellCount + readoutIds.size() + keyIds.size());
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        items.push_back({.kind = ItemKind::row, .index = i, .id = std::string(rows[i].id)});
    }
    for (std::size_t m = 0; m < destinationMenus + miscMenus; ++m)
    {
        items.push_back({.kind = ItemKind::menu, .index = m, .id = menuId(m)});
    }
    for (std::size_t c = 0; c < editorCellCount; ++c)
    {
        items.push_back({.kind = ItemKind::cell, .index = c, .id = cellId(static_cast<EditorCell>(c))});
    }
    for (std::size_t r = 0; r < readoutIds.size(); ++r)
    {
        items.push_back({.kind = ItemKind::readout, .index = r, .id = std::string(readoutIds[r])});
    }
    for (std::size_t k = 0; k < keyIds.size(); ++k)
    {
        items.push_back({.kind = ItemKind::keys, .index = k, .id = std::string(keyIds[k])});
    }
    return items;
}

std::vector<Elsewhere> elsewhere()
{
    const std::string settings = "the settings page (task 5): a per-instance setting, not an edit of the patch";
    const std::string program = "the browser (task 5): the program and the bank";
    return {
        {.id = std::string(session::tuneName), .reason = settings},
        {.id = std::string(session::driftName), .reason = settings},
        {.id = std::string(session::realtimeName), .reason = settings},
        {.id = std::string(session::renderName), .reason = settings},
        {.id = std::string(session::bankFileName), .reason = program},
        {.id = std::string(session::programNumberName), .reason = program},
        {.id = std::string(session::factoryBankName), .reason = program},
        {.id = std::string(session::seedName), .reason = "the engine's, never shown"},
    };
}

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

std::string_view nameOf(Candidate c) noexcept
{
    switch (c)
    {
    case Candidate::partView:
        return "A. Part view";
    case Candidate::bothParts:
        return "B. Both parts";
    case Candidate::pages:
        return "C. Pages";
    }
    return {};
}

// ---------------------------------------------------------------------------
// The arrangements

namespace
{

// The metrics every candidate shares (design pixels at 100 %). A knob's dial
// is min(width, height - 32), so 46 x 64 gives a 32 px dial (task 2's 64 x 84
// gives 52).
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
constexpr int miniSide = 28; ///< a dial alone (a slot's amount)
constexpr int slotMenuW = 94;
constexpr int slotMenuH = 26;
constexpr int slotW = slotMenuW + 2 + miniSide;
constexpr int stepColumnW = 56;
constexpr int lowestKey = 36;  ///< C1 in JUCE's names (middle C is C3)
constexpr int highestKey = 96; ///< C6

/// A part's band: a menu row, a knob row.
constexpr int partH = titleH + menuH + inner + knobH + pad;
/// A modulation panel: the source's knobs, then its two slots.
constexpr int modH = titleH + knobH + inner + miniSide + pad;
/// The arpeggiator's content: a hold row, a transpose row, a velocity row.
constexpr int arpH = toggleH + 2 + stepH + inner + stepH + 2;

class Builder
{
public:
    explicit Builder(Candidate c)
    {
        a.candidate = c;
        a.keysHeight = keysH;
    }

    void panel(const juce::String& title, juce::Rectangle<int> b, Need n)
    {
        a.panels.push_back({.title = title, .need = n, .bounds = b});
    }

    void put(std::string id, juce::Rectangle<int> b, Need n, const juce::String& caption)
    {
        a.places.push_back({.id = std::move(id), .need = n, .bounds = b, .caption = caption});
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

    Arrangement a;
};

std::string join(std::string_view prefix, std::string_view suffix)
{
    std::string s(prefix);
    s += '.';
    s += suffix;
    return s;
}

/// The part letter and its IDs' prefix.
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

int ampPanel(Builder& b, int part, int x, int y, Need n, bool withLink)
{
    const auto prefix = join("amp_env", partLetter(part));
    constexpr int w = (2 * pad) + (4 * knobW) + (3 * inner);
    b.panel(part == 0 ? "Amp Env A" : "Amp Env B", {x, y, w, partH}, n);
    const int top = y + titleH;
    if (withLink)
    {
        // The link joins both parts' envelopes: shown wherever an envelope is.
        const Need any{.part = -1, .page = n.page, .stepPage = -1};
        b.put(cellId(EditorCell::ampLink), {x + pad, top + ((menuH - toggleH) / 2), 92, toggleH}, any, "Link A/B");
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
int partBand(Builder& b, int part, int x, int y, Need n, bool withLink)
{
    int cx = x;
    cx += oscPanel(b, part * 2, cx, y, n) + gap;
    cx += oscPanel(b, (part * 2) + 1, cx, y, n) + gap;
    cx += filterPanel(b, part, cx, y, n) + gap;
    cx += ampPanel(b, part, cx, y, n, withLink);
    return cx - x;
}

constexpr int filterControlW = (2 * pad) + (3 * knobW) + (2 * inner);

int filterControlPanel(Builder& b, int x, int y, Need n)
{
    b.panel("Filter Control", {x, y, filterControlW, partH}, n);
    const int top = y + titleH;
    b.put("filter_control.warm_drive", {x + pad, top + ((menuH - toggleH) / 2), 92, toggleH}, n, "Warm Drive");
    int cx = x + pad;
    const int knobs = top + menuH + inner;
    cx = b.row("filter_control.cutoff", cx, knobs, n, "Cutoff");
    cx = b.row("filter_control.resonance", cx, knobs, n, "Reso");
    (void)b.row("filter_control.keytrack", cx, knobs, n, "Keytrack");
    return filterControlW;
}

constexpr int voiceW = (2 * pad) + (2 * stepW) + inner + 22;

/// Polyphony, the bend range, portamento and its mode; Mono Legato in the
/// title.
int voicePanel(Builder& b, int x, int y, int h, Need n)
{
    b.panel("Voice", {x, y, voiceW, h}, n);
    b.put("voice.mono_legato", {x + voiceW - pad - toggleW, y, toggleW, toggleH}, n, "Legato");
    const int top = y + titleH;
    b.put("voice.polyphony", {x + pad, top, stepW, stepH}, n, "Polyphony");
    b.put("voice.bend_range", {x + pad + stepW + inner, top, stepW, stepH}, n, "Bend");
    const int knobs = top + menuH + inner;
    const int cx = b.row("voice.portamento", x + pad, knobs, n, "Glide");
    (void)b.row("voice.portamento_mode", cx, knobs, n, "Mode");
    return voiceW;
}

/// A source's two slots: a destination box and its amount's dial each.
void slots(Builder& b, std::size_t source, int x, int y, Need n)
{
    for (std::size_t s = 0; s < 2; ++s)
    {
        const int sx = x + (static_cast<int>(s) * (slotW + inner));
        const auto slot = (source * 2) + s;
        b.put(menuId(slot), {sx, y, slotMenuW, slotMenuH}, n, {});
        b.put(join(join("mod", slotKeys[source]), s == 0 ? "amount_1" : "amount_2"),
              {sx + slotMenuW + 2, y - 1, miniSide, miniSide}, n, {});
    }
}

constexpr int modW = (2 * pad) + (2 * slotW) + inner;

int modEnvPanel(Builder& b, int k, int x, int y, Need n)
{
    const auto prefix = k == 0 ? std::string_view("mod_env.1") : std::string_view("mod_env.2");
    b.panel(k == 0 ? "Mod Env 1" : "Mod Env 2", {x, y, modW, modH}, n);
    int cx = x + pad;
    const int top = y + titleH;
    for (const auto& [suffix, caption] : std::array{
             std::pair{"attack", "Attack"},
             std::pair{"decay", "Decay"},
             std::pair{"sustain", "Sustain"},
             std::pair{"release", "Release"},
         })
    {
        cx = b.row(join(prefix, suffix), cx, top, n, caption);
    }
    slots(b, static_cast<std::size_t>(k), x + pad, top + knobH + inner, n);
    return modW;
}

int lfoPanel(Builder& b, int k, int x, int y, Need n)
{
    const auto prefix = k == 0 ? std::string_view("lfo.1") : std::string_view("lfo.2");
    b.panel(k == 0 ? "LFO 1" : "LFO 2", {x, y, modW, modH}, n);
    b.put(join(prefix, "free"), {x + modW - pad - toggleW, y, toggleW, toggleH}, n, "Free");
    const int top = y + titleH;
    int cx = b.row(join(prefix, "wave"), x + pad, top, n, "Wave");
    cx = b.row(join(prefix, "rate"), cx, top, n, "Rate");
    cx = b.row(join(prefix, "gain"), cx, top, n, "Gain");
    (void)b.row(join(prefix, "offset"), cx, top, n, "Offset");
    slots(b, 2 + static_cast<std::size_t>(k), x + pad, top + knobH + inner, n);
    return modW;
}

constexpr int miscW = (2 * pad) + (4 * slotW) + (3 * inner);

/// A misc panel: two sources, each with its two slots below it.
int miscPanel(Builder& b, int k, int x, int y, Need n)
{
    b.panel(k == 0 ? "Misc 1" : "Misc 2", {x, y, miscW, modH}, n);
    const int top = y + titleH;
    for (std::size_t s = 0; s < 2; ++s)
    {
        const auto source = (static_cast<std::size_t>(k) * 2) + s;
        const int sx = x + pad + (static_cast<int>(s) * (2 * (slotW + inner)));
        b.put(menuId(destinationMenus + source), {sx, top + ((knobH - menuH) / 2), 150, menuH}, n,
              s == 0 ? "Source 1" : "Source 2");
        slots(b, 4 + source, sx, top + knobH + inner, n);
    }
    return miscW;
}

/// The six modulation panels in two rows: the envelopes and LFOs, then the
/// misc panels.
juce::Point<int> modBlock(Builder& b, int x, int y, Need n)
{
    int cx = x;
    cx += modEnvPanel(b, 0, cx, y, n) + gap;
    cx += modEnvPanel(b, 1, cx, y, n) + gap;
    cx += lfoPanel(b, 0, cx, y, n) + gap;
    cx += lfoPanel(b, 1, cx, y, n);
    const int width = cx - x;
    const int y2 = y + modH + gap;
    cx = x;
    cx += miscPanel(b, 0, cx, y2, n) + gap;
    (void)miscPanel(b, 1, cx, y2, n);
    return {width, (2 * modH) + gap};
}

constexpr int readoutW = 82;

/// Mix A, Mix B and Main Volume in a column, the meter and Voices beside.
int mixerColumn(Builder& b, int x, int y, int w, int h, Need n)
{
    b.panel("Mixer", {x, y, w, h}, n);
    const int top = y + titleH;
    int cy = top;
    for (const auto& [id, caption] : std::array{
             std::pair{"mix.a", "Mix A"},
             std::pair{"mix.b", "Mix B"},
             std::pair{"main.volume", "Main"},
         })
    {
        (void)b.row(id, x + pad, cy, n, caption);
        cy += knobH + inner;
    }
    const int rx = x + pad + knobW + inner;
    b.put(std::string(readoutIds[0]), {rx, top, 34, h - titleH - pad}, n, {});
    b.put(std::string(readoutIds[1]), {rx + 34, top, readoutW - 34, h - titleH - pad}, n, {});
    return w;
}

/// The three in a row (C's Voice page; its readouts are in the header).
int mixerRow(Builder& b, int x, int y, Need n)
{
    constexpr int w = (2 * pad) + (3 * knobW) + (2 * inner);
    b.panel("Mixer", {x, y, w, partH}, n);
    const int knobs = y + titleH + menuH + inner;
    int cx = x + pad;
    cx = b.row("mix.a", cx, knobs, n, "Mix A");
    cx = b.row("mix.b", cx, knobs, n, "Mix B");
    (void)b.row("main.volume", cx, knobs, n, "Main");
    return w;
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

/// An effect's controls in one row from x; returns their width.
int effectRow(Builder& b, const Effect& e, int x, int y, Need n)
{
    int cx = x;
    for (const auto& r : e.rows)
    {
        cx = b.row(r.id, cx, y, n, r.caption);
    }
    return cx - inner - x;
}

/// The arpeggiator's controls and its steps, from x, y; returns the width.
int arpContent(Builder& b, int x, int y, Need n)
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
    b.put(cellId(EditorCell::stepPage), {cx, y + stepH + inner + 10, 88, 24}, n, "Steps");
    cx += 88 + gap;
    for (int page = 0; page < 2; ++page)
    {
        for (int s = 0; s < 8; ++s)
        {
            const int step = (page * 8) + s + 1;
            const Need need{.part = n.part, .page = n.page, .stepPage = page};
            const int sx = cx + (s * (stepColumnW + inner));
            const auto prefix = juce::String("arp.step_") + juce::String(step).paddedLeft('0', 2);
            const auto p = prefix.toStdString();
            b.put(join(p, "hold"), {sx, y, stepColumnW, toggleH}, need, "Hold");
            b.put(join(p, "transpose"), {sx, y + toggleH + 2, stepColumnW, stepH}, need, juce::String(step));
            b.put(join(p, "velocity"), {sx, y + toggleH + 2 + stepH + inner, stepColumnW, stepH}, need, {});
        }
    }
    return cx + (8 * stepColumnW) + (7 * inner) - x;
}

/// The header: Part select, Solo, Sync, the display line, Size and Keys;
/// the readouts too where `readouts`.
void header(Builder& b, int width, bool readouts)
{
    const Need any;
    const int y = margin;
    int x = margin + 112; // the wordmark
    b.put(cellId(EditorCell::part), {x, y + 4, 80, 24}, any, "Part");
    x += 80 + gap;
    b.put(cellId(EditorCell::solo), {x, y + 5, toggleW, toggleH}, any, "Solo");
    x += toggleW + inner;
    b.put("tempo.sync", {x, y + 5, toggleW, toggleH}, any, "Sync");
    x += toggleW + gap;
    const int right = margin + width;
    int rx = right - 56;
    b.put(cellId(EditorCell::keyboardHidden), {rx, y + 4, 56, 24}, any, "Keys");
    rx -= 56 + inner;
    b.put(cellId(EditorCell::scale), {rx, y + 4, 56, 24}, any, "Size");
    rx -= gap;
    if (readouts)
    {
        rx -= readoutW + 34;
        b.put(std::string(readoutIds[0]), {rx, y, 34, headerH}, any, {});
        b.put(std::string(readoutIds[1]), {rx + 34, y, readoutW, headerH}, any, {});
        rx -= gap;
    }
    b.put("display", {x, y + 2, std::min(420, rx - x), headerH - 4}, any, {});
}

void keyStrip(Builder& b, int width, int y)
{
    const Need any;
    b.put(std::string(keyIds[1]), {margin, y, 24, keysH}, any, "Pitch");
    b.put(std::string(keyIds[2]), {margin + 24 + inner, y, 24, keysH}, any, "Mod");
    const int kx = margin + (2 * (24 + inner)) + inner;
    b.put(std::string(keyIds[0]), {kx, y, width - (kx - margin), keysH}, any, {});
}

/// Tabs along a deck's top: each an on box (if any) and a name.
void deckTabs(Builder& b, const std::vector<std::pair<juce::String, std::string_view>>& pages, int x, int y, int tabW)
{
    const Need any;
    for (std::size_t i = 0; i < pages.size(); ++i)
    {
        const int tx = x + (static_cast<int>(i) * tabW);
        b.a.pages.push_back(pages[i].first);
        const int onW = pages[i].second.empty() ? 0 : 20;
        if (onW > 0)
        {
            b.put(std::string(pages[i].second), {tx + 2, y, 18, tabH}, any, {});
        }
        b.a.tabs.push_back(
            {.name = pages[i].first, .page = static_cast<int>(i), .bounds = {tx + onW + 2, y, tabW - onW - 4, tabH}});
    }
}

/// A: Part select shows one part; Filter Control beside it; the modulation
/// below with the mixer; a deck of the arpeggiator and the effects beside
/// Voice; the keyboard.
Arrangement partView()
{
    Builder b(Candidate::partView);
    b.a.partSelectShows = true;
    int y = margin + headerH + gap;
    int width = 0;
    for (int part = 0; part < 2; ++part)
    {
        const Need n{.part = part, .page = -1, .stepPage = -1};
        width = partBand(b, part, margin, y, n, part == 0);
    }
    const Need any;
    (void)filterControlPanel(b, margin + width + gap, y, any);
    width += gap + filterControlW;
    y += partH + gap;
    const auto mods = modBlock(b, margin, y, any);
    (void)mixerColumn(b, margin + mods.x + gap, y, width - mods.x - gap, mods.y, any);
    y += mods.y + gap;

    constexpr int deckH = tabH + inner + arpH + pad;
    (void)voicePanel(b, margin, y, deckH, any);
    const int dx = margin + voiceW + gap;
    const int dw = width - voiceW - gap;
    b.panel({}, {dx, y, dw, deckH}, any);
    std::vector<std::pair<juce::String, std::string_view>> pages{{"Arpeggiator", "arp.on"}};
    const auto fx = effects();
    for (const auto& e : fx)
    {
        pages.emplace_back(e.name, e.on);
    }
    deckTabs(b, pages, dx + pad, y + 1, 118);
    const int cy = y + tabH + inner;
    (void)arpContent(b, dx + pad, cy, {.part = -1, .page = 0, .stepPage = -1});
    for (std::size_t i = 0; i < fx.size(); ++i)
    {
        (void)effectRow(b, fx[i], dx + pad, cy, {.part = -1, .page = static_cast<int>(i) + 1, .stepPage = -1});
    }
    y += deckH + gap;
    header(b, width, false);
    keyStrip(b, width, y);
    b.a.size = {width + (2 * margin), y + keysH + margin};
    return b.a;
}

/// B: both parts at once; Filter Control and Voice beside them; a deck of
/// the modulation, the arpeggiator and the effects beside the mixer.
Arrangement bothParts()
{
    Builder b(Candidate::bothParts);
    const Need any;
    int y = margin + headerH + gap;
    int width = partBand(b, 0, margin, y, any, true);
    (void)partBand(b, 1, margin, y + partH + gap, any, false);
    const int rx = margin + width + gap;
    (void)filterControlPanel(b, rx, y, any);
    (void)voicePanel(b, rx, y + partH + gap, partH, any);
    width += gap + filterControlW;
    y += (2 * partH) + (2 * gap);

    const int dx = margin;
    const int deckH = tabH + inner + (2 * modH) + gap + pad;
    const int dw = (2 * pad) + (4 * modW) + (3 * gap);
    b.panel({}, {dx, y, dw, deckH}, any);
    std::vector<std::pair<juce::String, std::string_view>> pages{{"Modulation", {}}, {"Arpeggiator", "arp.on"}};
    const auto fx = effects();
    for (const auto& e : fx)
    {
        pages.emplace_back(e.name, e.on);
    }
    deckTabs(b, pages, dx + pad, y + 1, 114);
    const int cy = y + tabH + inner;
    (void)modBlock(b, dx + pad, cy, {.part = -1, .page = 0, .stepPage = -1});
    (void)arpContent(b, dx + pad, cy, {.part = -1, .page = 1, .stepPage = -1});
    for (std::size_t i = 0; i < fx.size(); ++i)
    {
        (void)effectRow(b, fx[i], dx + pad, cy, {.part = -1, .page = static_cast<int>(i) + 2, .stepPage = -1});
    }
    (void)mixerColumn(b, dx + dw + gap, y, width - dw - gap, deckH, any);
    y += deckH + gap;
    header(b, width, false);
    keyStrip(b, width, y);
    b.a.size = {width + (2 * margin), y + keysH + margin};
    return b.a;
}

/// C: four pages under the header: Voice (both parts, Filter Control,
/// Voice, the mixer), Modulation, Effects (all seven) and the arpeggiator.
Arrangement pages()
{
    Builder b(Candidate::pages);
    const int top = margin + headerH + gap;
    const int body = top + tabH + inner;
    int width = 0;
    int height = 0;

    // Voice.
    {
        const Need n{.part = -1, .page = 0, .stepPage = -1};
        int y = body;
        width = partBand(b, 0, margin, y, n, true);
        y += partH + gap;
        (void)partBand(b, 1, margin, y, n, false);
        y += partH + gap;
        int cx = margin;
        cx += filterControlPanel(b, cx, y, n) + gap;
        cx += voicePanel(b, cx, y, partH, n) + gap;
        (void)mixerRow(b, cx, y, n);
        height = y + partH - body;
    }
    // Modulation.
    {
        const auto m = modBlock(b, margin, body, {.part = -1, .page = 1, .stepPage = -1});
        width = std::max(width, m.x);
        height = std::max(height, m.y);
    }
    // Effects: each in a panel with its on box in the title, packed in rows.
    {
        const Need n{.part = -1, .page = 2, .stepPage = -1};
        int x = margin;
        int y = body;
        constexpr int rowH = titleH + knobH + pad;
        for (const auto& e : effects())
        {
            int w = 0;
            {
                // Measure the row by placing it in a scratch builder.
                Builder scratch(Candidate::pages);
                w = (2 * pad) + effectRow(scratch, e, 0, 0, n);
            }
            if (x > margin && x + w > margin + width)
            {
                x = margin;
                y += rowH + gap;
            }
            b.panel(e.name, {x, y, w, rowH}, n);
            b.put(std::string(e.on), {x + w - pad - toggleW, y, toggleW, toggleH}, n, "On");
            (void)effectRow(b, e, x + pad, y + titleH, n);
            x += w + gap;
        }
        height = std::max(height, y + rowH - body);
    }
    // The arpeggiator.
    {
        const Need n{.part = -1, .page = 3, .stepPage = -1};
        const int h = titleH + arpH + pad;
        Builder scratch(Candidate::pages);
        const int w = (2 * pad) + arpContent(scratch, 0, 0, n);
        b.panel("Arpeggiator", {margin, body, w, h}, n);
        b.put("arp.on", {margin + w - pad - toggleW, body, toggleW, toggleH}, n, "On");
        (void)arpContent(b, margin + pad, body + titleH, n);
        height = std::max(height, h);
    }
    const std::vector<juce::String> names{"Voice", "Modulation", "Effects", "Arpeggiator"};
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        b.a.pages.push_back(names[i]);
        const Tab tab{
            .name = names[i],
            .page = static_cast<int>(i),
            .bounds = {margin + (static_cast<int>(i) * 124), top, 120, tabH},
        };
        b.a.tabs.push_back(tab);
    }
    const int y = body + height + gap;
    header(b, width, true);
    keyStrip(b, width, y);
    b.a.size = {width + (2 * margin), y + keysH + margin};
    return b.a;
}

} // namespace

Arrangement arrange(Candidate c)
{
    switch (c)
    {
    case Candidate::partView:
        return partView();
    case Candidate::bothParts:
        return bothParts();
    case Candidate::pages:
        return pages();
    }
    return {};
}

// ---------------------------------------------------------------------------
// Measures

Reach reach(const Arrangement& a)
{
    Reach r;
    const auto items = editorItems();
    for (const auto& item : items)
    {
        const auto n = std::ranges::count_if(a.places, [&](const Place& p) { return p.id == item.id; });
        if (n == 0)
        {
            r.missing.push_back(item.id);
        }
        else if (n > 1)
        {
            r.twice.push_back(item.id);
        }
    }
    for (const auto& p : a.places)
    {
        const bool known = std::ranges::any_of(items, [&](const Item& i) { return i.id == p.id; });
        if (!known && p.id != "display")
        {
            r.unknown.push_back(p.id);
        }
    }
    return r;
}

std::vector<View> views(const Arrangement& a)
{
    std::vector<View> all;
    const int parts = a.partSelectShows ? 2 : 1;
    const int pageCount = std::max(1, static_cast<int>(a.pages.size()));
    for (int part = 0; part < parts; ++part)
    {
        for (int page = 0; page < pageCount; ++page)
        {
            for (int step = 0; step < 2; ++step)
            {
                all.push_back({.part = part, .page = page, .stepPage = step});
            }
        }
    }
    return all;
}

std::vector<std::string> collisions(const Arrangement& a)
{
    std::vector<std::string> found;
    const juce::Rectangle<int> design(0, 0, a.size.x, a.size.y);
    for (const auto& p : a.places)
    {
        if (!design.contains(p.bounds))
        {
            found.push_back(p.id + " outside the design");
        }
    }
    for (const auto& v : views(a))
    {
        std::vector<const Place*> shown;
        for (const auto& p : a.places)
        {
            if (shows(p.need, v))
            {
                shown.push_back(&p);
            }
        }
        for (std::size_t i = 0; i < shown.size(); ++i)
        {
            for (std::size_t j = i + 1; j < shown.size(); ++j)
            {
                if (shown[i]->bounds.intersects(shown[j]->bounds))
                {
                    found.push_back(shown[i]->id + " and " + shown[j]->id);
                }
            }
            for (const auto& t : a.tabs)
            {
                if (shown[i]->bounds.intersects(t.bounds))
                {
                    found.push_back(shown[i]->id + " and the tab " + t.name.toStdString());
                }
            }
        }
    }
    std::ranges::sort(found);
    const auto [first, last] = std::ranges::unique(found);
    found.erase(first, last);
    return found;
}

Clicks clicks(const Arrangement& a, std::optional<ItemKind> kind)
{
    Clicks c;
    int count = 0;
    int total = 0;
    for (const auto& item : editorItems())
    {
        if (kind.has_value() && item.kind != kind.value_or(ItemKind::row))
        {
            continue;
        }
        const int n = clicksTo(a, item.id);
        if (n < 0)
        {
            continue;
        }
        ++count;
        total += n;
        c.items.at(static_cast<std::size_t>(std::min(n, 3))) += 1;
        c.most = std::max(c.most, n);
        c.shownAtHome += n == 0 ? 1 : 0;
    }
    c.mean = count > 0 ? static_cast<double>(total) / static_cast<double>(count) : 0.0;
    return c;
}

int clicksTo(const Arrangement& a, std::string_view id)
{
    for (const auto& p : a.places)
    {
        if (p.id == id)
        {
            return clicksFromHome(p.need);
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// The modulation menus and the switches

namespace
{

float valueOfStep(std::size_t k, std::size_t count) noexcept
{
    return count > 1 ? static_cast<float>(k) / static_cast<float>(count - 1) : 0.0f;
}

std::size_t stepOfValue(float v, std::size_t count) noexcept
{
    if (count <= 1)
    {
        return 0;
    }
    const auto last = static_cast<float>(count - 1);
    return static_cast<std::size_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * last));
}

juce::String labelText(std::string_view label)
{
    if (label == "None")
    {
        return "-";
    }
    return juce::String::fromUTF8(label.data(), static_cast<int>(label.size()));
}

} // namespace

std::size_t ModMenus::size() const noexcept
{
    return destinationMenus + miscMenus;
}

float ModMenus::value(std::size_t i) const noexcept
{
    if (i < destinationMenus)
    {
        return valueOfStep(static_cast<std::size_t>(processor->destination(i)), mod::destinationCount);
    }
    return valueOfStep(static_cast<std::size_t>(processor->miscSource(i - destinationMenus)), mod::sourceCount);
}

float ModMenus::defaultValue(std::size_t /*i*/) const noexcept
{
    return 0.0f;
}

int ModMenus::steps(std::size_t i) const noexcept
{
    return static_cast<int>(i < destinationMenus ? mod::destinationCount : mod::sourceCount);
}

juce::String ModMenus::text(std::size_t i, float value) const
{
    if (i < destinationMenus)
    {
        return labelText(menus::destinationKeys.at(stepOfValue(value, mod::destinationCount)).label);
    }
    return labelText(menus::sourceKeys.at(stepOfValue(value, mod::sourceCount)).label);
}

juce::String ModMenus::name(std::size_t i) const
{
    if (i < destinationMenus)
    {
        return juce::String(std::string(sourceNames.at(i / 2))) + " Destination " + juce::String((i % 2) + 1);
    }
    return juce::String(std::string(sourceNames.at(4 + i - destinationMenus))) + " Source";
}

std::optional<float> ModMenus::parse(std::size_t i, const juce::String& text) const
{
    const auto count = static_cast<std::size_t>(steps(i));
    for (std::size_t k = 0; k < count; ++k)
    {
        const float v = valueOfStep(k, count);
        if (this->text(i, v).equalsIgnoreCase(text.trim()))
        {
            return v;
        }
    }
    return std::nullopt;
}

void ModMenus::begin(std::size_t /*i*/) {}

void ModMenus::set(std::size_t i, float value)
{
    if (i < destinationMenus)
    {
        processor->setDestination(i, static_cast<mod::Destination>(stepOfValue(value, mod::destinationCount)));
        return;
    }
    processor->setMiscSource(i - destinationMenus, static_cast<mod::Source>(stepOfValue(value, mod::sourceCount)));
}

void ModMenus::end(std::size_t /*i*/) {}

float CellSwitches::value(std::size_t i) const noexcept
{
    const bool on = i == 0 ? processor->solo() : processor->ampLink();
    return on ? 1.0f : 0.0f;
}

float CellSwitches::defaultValue(std::size_t /*i*/) const noexcept
{
    return 0.0f;
}

int CellSwitches::steps(std::size_t /*i*/) const noexcept
{
    return 2;
}

juce::String CellSwitches::text(std::size_t /*i*/, float value) const
{
    return value >= 0.5f ? "On" : "Off";
}

juce::String CellSwitches::name(std::size_t i) const
{
    return i == 0 ? "Solo" : "AmpEnv Link";
}

std::optional<float> CellSwitches::parse(std::size_t /*i*/, const juce::String& text) const
{
    if (text.equalsIgnoreCase("on"))
    {
        return 1.0f;
    }
    if (text.equalsIgnoreCase("off"))
    {
        return 0.0f;
    }
    return std::nullopt;
}

void CellSwitches::begin(std::size_t /*i*/) {}

void CellSwitches::set(std::size_t i, float value)
{
    if (i == 0)
    {
        processor->setSolo(value >= 0.5f);
        return;
    }
    processor->setAmpLink(value >= 0.5f);
}

void CellSwitches::end(std::size_t /*i*/) {}

namespace
{

juce::String groupName(menus::MenuGroup g)
{
    switch (g)
    {
    case menus::MenuGroup::oscillators:
        return "Oscillators";
    case menus::MenuGroup::filters:
        return "Filters";
    case menus::MenuGroup::misc:
        return "Misc";
    case menus::MenuGroup::none:
        break;
    }
    return {};
}

} // namespace

juce::PopupMenu destinationPopup(std::size_t current)
{
    juce::PopupMenu m;
    m.addItem(1, "-", true, current == 0);
    auto group = menus::MenuGroup::none;
    for (std::size_t k = 1; k < menus::destinationKeys.size(); ++k)
    {
        const auto& row = menus::destinationKeys.at(k);
        if (row.group != group)
        {
            if (group != menus::MenuGroup::none)
            {
                m.addColumnBreak();
            }
            group = row.group;
            m.addSectionHeader(groupName(group));
        }
        m.addItem(static_cast<int>(k) + 1, labelText(row.label), true, current == k);
    }
    return m;
}

// ---------------------------------------------------------------------------
// Candidate components

namespace
{

/// JUCE-free defaults for a candidate control's mouse rules (a named maker: `Interaction{}` before another
/// argument is misread by clang-tidy's trailing-comma check).
anoesis::gui::Interaction defaultInteraction()
{
    return {};
}

/// A dial alone, for a slot's amount: bipolar, its value shown on the
/// display line while dragged or clicked (a candidate for libs/gui's Knob).
class MiniKnob final : public anoesis::gui::Control
{
public:
    MiniKnob(anoesis::gui::ControlTable& table, std::size_t index, const anoesis::gui::Theme& theme)
        : Control(table, index, theme, defaultInteraction(), Role::knob)
    {
        setSize(miniSide, miniSide);
    }

    void paint(juce::Graphics& g) override
    {
        const auto& c = theme().colour;
        const auto b = getLocalBounds().toFloat().reduced(2.0f);
        const auto mid = b.getCentre();
        const float r = (b.getWidth() * 0.5f) - 1.0f;
        constexpr float start = -0.75f * std::numbers::pi_v<float>;
        constexpr float end = 0.75f * std::numbers::pi_v<float>;
        const float angle = start + ((end - start) * shown());
        juce::Path track;
        track.addCentredArc(mid.x, mid.y, r, r, 0.0f, start, end, true);
        g.setColour(c.track);
        g.strokePath(track, juce::PathStrokeType(1.0f));
        juce::Path arc;
        arc.addCentredArc(mid.x, mid.y, r, r, 0.0f, std::min(0.0f, angle), std::max(0.0f, angle), true);
        g.setColour(c.accent);
        g.strokePath(arc, juce::PathStrokeType(theme().size.arcWidth));
        const auto face = b.reduced(5.0f);
        g.setColour(c.knobBody);
        g.fillEllipse(face);
        g.setColour(c.knobEdge);
        g.drawEllipse(face, theme().size.rule);
        g.setColour(c.pointer);
        const juce::Point<float> tip(mid.x + (std::sin(angle) * face.getWidth() * 0.45f),
                                     mid.y - (std::cos(angle) * face.getWidth() * 0.45f));
        g.drawLine({mid, tip}, 1.5f);
    }

protected:
    [[nodiscard]] juce::Point<float> centre() const override
    {
        return getLocalBounds().toFloat().getCentre();
    }
};

/// A slot's destination: a box with the entry and a ▼, no caption (a
/// candidate for libs/gui's MenuButton without one). Its popup is "-", then
/// the destinations in three headed columns.
class SlotMenu final : public anoesis::gui::Control
{
public:
    SlotMenu(anoesis::gui::ControlTable& table, std::size_t index, const anoesis::gui::Theme& theme)
        : Control(table, index, theme, defaultInteraction(), Role::menu)
    {
        setSize(slotMenuW, slotMenuH);
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = theme();
        const auto& c = t.colour;
        const auto box = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(c.knobBody.interpolatedWith(c.panel, 0.4f));
        g.fillRoundedRectangle(box, t.size.corner * 0.5f);
        g.setColour(c.panelEdge);
        g.drawRoundedRectangle(box, t.size.corner * 0.5f, t.size.rule * 0.75f);
        auto area = box.reduced(5.0f, 2.0f);
        const auto arrow = area.removeFromRight(8.0f);
        juce::Path down;
        down.addTriangle(arrow.getX(), arrow.getCentreY() - 2.5f, arrow.getRight(), arrow.getCentreY() - 2.5f,
                         arrow.getCentreX(), arrow.getCentreY() + 2.5f);
        g.setColour(c.accent);
        g.fillPath(down);
        g.setColour(c.value);
        g.setFont(t.valueFont());
        g.drawFittedText(table().text(index(), shown()), area.toNearestInt(), juce::Justification::centredLeft, 1,
                         0.75f);
        paintFocus(g, box);
    }

    void activate() override
    {
        menu().showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
                             [safe = juce::Component::SafePointer<SlotMenu>(this)](int item)
                             {
                                 if (safe != nullptr && item > 0)
                                 {
                                     const auto count = static_cast<std::size_t>(safe->table().steps(safe->index()));
                                     safe->gestures().setInOneGesture(
                                         valueOfStep(static_cast<std::size_t>(item - 1), count));
                                 }
                             });
    }

    [[nodiscard]] juce::PopupMenu menu() const
    {
        const auto count = static_cast<std::size_t>(table().steps(index()));
        return destinationPopup(stepOfValue(shown(), count));
    }
};

std::unique_ptr<anoesis::gui::Control> rowControl(EditorControls& table, std::size_t row,
                                                  const anoesis::gui::Theme& theme, bool mini)
{
    const anoesis::gui::Interaction settings;
    if (mini)
    {
        return std::make_unique<MiniKnob>(table, row, theme);
    }
    switch (parameterTable().rows[row].kind)
    {
    case Kind::continuous:
        return std::make_unique<anoesis::gui::Knob>(table, row, theme, settings);
    case Kind::toggle:
        return std::make_unique<anoesis::gui::Toggle>(table, row, theme, settings);
    case Kind::stepped:
        return std::make_unique<anoesis::gui::Stepper>(table, row, theme, settings);
    case Kind::choice:
        return std::make_unique<anoesis::gui::MenuButton>(table, row, theme, settings);
    }
    return std::make_unique<anoesis::gui::Knob>(table, row, theme, settings);
}

} // namespace

Segments::Segments(const anoesis::gui::Theme& theme, juce::StringArray names) : look(&theme), labels(std::move(names))
{
}

void Segments::select(int index)
{
    if (index != current)
    {
        current = index;
        repaint();
    }
}

void Segments::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    auto b = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(c.panelEdge);
    g.drawRoundedRectangle(b, t.size.corner * 0.5f, t.size.rule);
    const float w = b.getWidth() / static_cast<float>(std::max(1, labels.size()));
    g.setFont(t.captionFont());
    for (int i = 0; i < labels.size(); ++i)
    {
        const auto cell = b.removeFromLeft(w);
        if (i == current)
        {
            g.setColour(c.accent);
            g.fillRoundedRectangle(cell.reduced(2.0f), t.size.corner * 0.4f);
        }
        g.setColour(i == current ? c.onAccent : c.label);
        g.drawText(labels[i], cell.toNearestInt(), juce::Justification::centred, false);
    }
}

void Segments::mouseUp(const juce::MouseEvent& e)
{
    const int n = std::max(1, labels.size());
    const int i = std::clamp((e.x * n) / std::max(1, getWidth()), 0, n - 1);
    select(i);
    if (onSelect)
    {
        onSelect(i);
    }
}

TabStrip::TabStrip(const anoesis::gui::Theme& theme, std::vector<Tab> tabs, juce::Point<int> origin)
    : look(&theme), all(std::move(tabs)), at(origin)
{
}

void TabStrip::select(int page)
{
    if (page != current)
    {
        current = page;
        repaint();
    }
}

juce::Rectangle<int> TabStrip::area(const Tab& t) const
{
    return t.bounds - at;
}

void TabStrip::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    g.setFont(t.headingFont());
    for (const auto& tab : all)
    {
        const auto b = area(tab);
        const bool on = tab.page == current;
        g.setColour(on ? c.heading : c.label);
        g.drawText(t.caption(tab.name), b.reduced(2, 0), juce::Justification::centredLeft, true);
        if (on)
        {
            g.setColour(c.accent);
            g.fillRect(b.withTop(b.getBottom() - 2).withWidth(std::min(b.getWidth(), 40)));
        }
    }
}

void TabStrip::mouseUp(const juce::MouseEvent& e)
{
    for (const auto& tab : all)
    {
        if (area(tab).contains(e.getPosition()))
        {
            select(tab.page);
            if (onSelect)
            {
                onSelect(tab.page);
            }
            return;
        }
    }
}

void DisplayStrip::show(juce::String name, juce::String value)
{
    shownName = std::move(name);
    shownValue = std::move(value);
    repaint();
}

void DisplayStrip::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    g.setColour(c.lcdBack);
    g.fillRoundedRectangle(b, t.size.corner * 0.5f);
    g.setColour(c.lcdText);
    g.setFont(t.lcdFont());
    auto text = getLocalBounds().reduced(10, 0);
    g.drawText("001  " + shownName, text.removeFromLeft(text.getWidth() / 2), juce::Justification::centredLeft, true);
    g.setColour(c.lcdText);
    g.drawText(shownValue, text, juce::Justification::centredRight, true);
}

// ---------------------------------------------------------------------------
// CandidateView

CandidateView::CandidateView(PluginProcessor& p, Arrangement arrangement)
    : processor(&p),
      layout(std::move(arrangement)),
      look(brutalisTheme()),
      lookAndFeel(look),
      rows(p),
      menus(p),
      switches(p),
      part(look, {"A", "B"}),
      stepPage(look, {"1-8", "9-16"}),
      tabs(look, layout.tabs, layout.tabs.empty() ? juce::Point<int>{} : layout.tabs.front().bounds.getPosition()),
      lcd(look)
{
    setLookAndFeel(&lookAndFeel);
    setSize(layout.size.x, layout.size.y);

    for (const auto& pb : layout.panels)
    {
        auto panel = std::make_unique<anoesis::gui::Panel>(look, pb.title);
        panel->setBounds(pb.bounds);
        addAndMakeVisible(*panel);
        placed.push_back({.component = panel.get(), .need = pb.need});
        panelViews.push_back(std::move(panel));
    }
    if (!layout.tabs.empty())
    {
        auto strip = layout.tabs.front().bounds;
        for (const auto& t : layout.tabs)
        {
            strip = strip.getUnion(t.bounds);
        }
        tabs.setBounds(strip);
        addAndMakeVisible(tabs);
        tabs.onSelect = [this](int page)
        {
            setView({.part = shown.part, .page = page, .stepPage = shown.stepPage});
        };
    }

    const auto showValue = [this](anoesis::gui::Control& c)
    {
        lcd.show(c.table().name(c.index()), c.table().text(c.index(), c.shown()));
    };

    for (const auto& pl : layout.places)
    {
        if (const auto row = rowIndex(pl.id))
        {
            const bool mini = pl.id.starts_with("mod.") && pl.id.contains(".amount_");
            auto c = rowControl(rows, *row, look, mini);
            if (pl.caption.isNotEmpty() || mini)
            {
                c->setCaption(pl.caption);
            }
            else
            {
                c->setCaption({});
            }
            c->onShowValue = showValue;
            rowControls.emplace_back(*row, c.get());
            put(*c, pl);
            owned.push_back(std::move(c));
            continue;
        }
        bool done = false;
        for (std::size_t m = 0; m < menus.size(); ++m)
        {
            if (pl.id == menuId(m))
            {
                std::unique_ptr<anoesis::gui::Control> c;
                if (m < destinationMenus)
                {
                    c = std::make_unique<SlotMenu>(menus, m, look);
                }
                else
                {
                    c = std::make_unique<anoesis::gui::MenuButton>(menus, m, look, anoesis::gui::Interaction{});
                    c->setCaption(pl.caption);
                }
                put(*c, pl);
                owned.push_back(std::move(c));
                done = true;
                break;
            }
        }
        if (done)
        {
            continue;
        }
        if (pl.id == cellId(EditorCell::solo) || pl.id == cellId(EditorCell::ampLink))
        {
            const std::size_t i = pl.id == cellId(EditorCell::solo) ? 0 : 1;
            auto c = std::make_unique<anoesis::gui::Toggle>(switches, i, look, anoesis::gui::Interaction{});
            c->setCaption(pl.caption);
            put(*c, pl);
            owned.push_back(std::move(c));
        }
        else if (pl.id == cellId(EditorCell::part))
        {
            part.onSelect = [this](int i)
            {
                processor->selectPart(static_cast<std::size_t>(i));
                if (layout.partSelectShows)
                {
                    setView({.part = i, .page = shown.page, .stepPage = shown.stepPage});
                }
            };
            put(part, pl);
        }
        else if (pl.id == cellId(EditorCell::stepPage))
        {
            stepPage.onSelect = [this](int i)
            {
                processor->showStepPage(static_cast<std::size_t>(i));
                setView({.part = shown.part, .page = shown.page, .stepPage = i});
            };
            put(stepPage, pl);
        }
        else if (pl.id == cellId(EditorCell::keyboardHidden) || pl.id == cellId(EditorCell::scale))
        {
            auto button = std::make_unique<juce::TextButton>(pl.caption);
            put(*button, pl);
            owned.push_back(std::move(button));
        }
        else if (pl.id == readoutIds[0])
        {
            auto readout = std::make_unique<ReadoutDisplay>(p, look);
            const auto voices =
                std::ranges::find_if(layout.places, [](const Place& q) { return q.id == readoutIds[1]; });
            auto b = pl.bounds;
            if (voices != layout.places.end())
            {
                b = b.getUnion(voices->bounds);
            }
            auto place = pl;
            place.bounds = b;
            put(*readout, place);
            byId.emplace_back(std::string(readoutIds[1]), readout.get());
            owned.push_back(std::move(readout));
        }
        else if (pl.id == keyIds[0])
        {
            auto keyboard = std::make_unique<ThemedKeyboard>(keyState, look);
            keyboard->setWantsKeyboardFocus(false);
            // Five octaves and a C, as the manual's keyboard (p. 29): 36 white
            // keys across the strip.
            keyboard->setAvailableRange(lowestKey, highestKey);
            keyboard->setScrollButtonsVisible(false);
            keyboard->setKeyWidth(static_cast<float>(pl.bounds.getWidth()) / 36.0f);
            keyboard->setLowestVisibleKey(lowestKey);
            put(*keyboard, pl);
            owned.push_back(std::move(keyboard));
        }
        else if (pl.id == keyIds[1] || pl.id == keyIds[2])
        {
            auto wheel = std::make_unique<anoesis::gui::Wheel>(look, pl.caption, pl.id == keyIds[1]);
            put(*wheel, pl);
            owned.push_back(std::move(wheel));
        }
        else if (pl.id == "display")
        {
            put(lcd, pl);
        }
    }
    // The on boxes sit over the tab strip.
    for (const auto& pl : layout.places)
    {
        if (const auto row = rowIndex(pl.id); row && pl.id.ends_with(".on"))
        {
            if (auto* c = control(*row))
            {
                c->toFront(false);
            }
        }
    }
    setView({});
}

CandidateView::~CandidateView()
{
    setLookAndFeel(nullptr);
}

void CandidateView::put(juce::Component& c, const Place& p)
{
    c.setBounds(p.bounds);
    addAndMakeVisible(c);
    placed.push_back({.component = &c, .need = p.need});
    byId.emplace_back(p.id, &c);
}

void CandidateView::setView(View v)
{
    shown = v;
    for (const auto& pl : placed)
    {
        pl.component->setVisible(shows(pl.need, v));
    }
    tabs.select(v.page);
    part.select(processor->selectedPart() == 1 ? 1 : 0);
    stepPage.select(v.stepPage);
    repaint();
}

juce::Component* CandidateView::find(std::string_view id) const
{
    for (const auto& [name, c] : byId)
    {
        if (name == id)
        {
            return c;
        }
    }
    return nullptr;
}

anoesis::gui::Control* CandidateView::control(std::size_t row) const
{
    for (const auto& [r, c] : rowControls)
    {
        if (r == row)
        {
            return c;
        }
    }
    return nullptr;
}

std::vector<anoesis::gui::Control*> CandidateView::placedControls() const
{
    std::vector<anoesis::gui::Control*> all;
    for (const auto& o : owned)
    {
        if (auto* c = dynamic_cast<anoesis::gui::Control*>(o.get()))
        {
            all.push_back(c);
        }
    }
    return all;
}

int CandidateView::shownCount() const
{
    int n = 0;
    for (const auto& pl : placed)
    {
        n += pl.component->isVisible() ? 1 : 0;
    }
    return n;
}

void CandidateView::paint(juce::Graphics& g)
{
    g.fillAll(look.colour.background);
    g.setColour(look.colour.heading);
    g.setFont(look.headingFont().withHeight(18.0f));
    g.drawText("BRUTALIS", juce::Rectangle<int>(margin + 4, margin, 104, headerH), juce::Justification::centredLeft,
               false);
    if (layout.keysHeight > 0)
    {
        g.setColour(look.colour.panel);
        g.fillRect(0, layout.size.y - margin - keysH - 2, getWidth(), keysH + 4);
    }
}

// ---------------------------------------------------------------------------
// Cutoff in Hz

float ownTermHz(float knob) noexcept
{
    const auto& law = anoesis::dsp::filterControlLaw;
    return law.anchorHz * std::exp2(law.octavesPerUnit * knob);
}

float staticCutoffHz(float knob, float control, double sampleRate) noexcept
{
    const auto& law = anoesis::dsp::filterControlLaw;
    const float hz = law.anchorHz * std::exp2(law.octavesPerUnit * (knob + control));
    return std::min(hz, static_cast<float>(0.495 * sampleRate));
}

juce::String hzText(float hz)
{
    if (hz >= 1000.0f)
    {
        return juce::String(hz / 1000.0f, 2) + " kHz";
    }
    return juce::String(hz, 1) + " Hz";
}

} // namespace brutalis::layout_candidates
