// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "settings_page.hpp"

#include "bank_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>

namespace brutalis
{

namespace
{

constexpr std::array<std::uint32_t, 5> factors{1, 2, 4, 8, 16};
constexpr float tuneLow = 400.0f;
constexpr float tuneHigh = 480.0f;
constexpr float driftHigh = 10.0f;

std::size_t factorIndex(std::uint32_t f) noexcept
{
    std::size_t i = 0;
    for (const auto factor : factors)
    {
        if (factor == f)
        {
            return i;
        }
        ++i;
    }
    return 0;
}

juce::String factorText(std::uint32_t f)
{
    return juce::String(static_cast<int>(f)) + "x";
}

juce::String settingText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

} // namespace

// ---------------------------------------------------------------------------
// The table

float SettingsTable::value(std::size_t i) const noexcept
{
    const auto s = processor->settings();
    const auto& store = processor->settingsStore();
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return std::clamp((s.masterTuneHz - tuneLow) / (tuneHigh - tuneLow), 0.0f, 1.0f);
    case Setting::drift:
        return std::clamp(s.driftCents / driftHigh, 0.0f, 1.0f);
    case Setting::realtime:
        return pending.value_or(static_cast<float>(factorIndex(s.realtime)) / 4.0f);
    case Setting::render:
        return pending.value_or(static_cast<float>(factorIndex(s.render)) / 4.0f);
    case Setting::respondToCcs:
        return store.respondsToCcs() ? 1.0f : 0.0f;
    case Setting::pickup:
        return store.picksUp() ? 1.0f : 0.0f;
    case Setting::programChanges:
        return store.respondsToProgramChanges() ? 1.0f : 0.0f;
    case Setting::bankSelect:
        return store.readsBankSelect() ? 1.0f : 0.0f;
    case Setting::cutoffInHz:
        try
        {
            return processor->cutoffInHz() ? 1.0f : 0.0f;
        }
        catch (...)
        {
            return 0.0f;
        }
    }
    return 0.0f;
}

float SettingsTable::defaultValue(std::size_t i) const noexcept
{
    const InstanceSettings d;
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return (d.masterTuneHz - tuneLow) / (tuneHigh - tuneLow);
    case Setting::drift:
        return d.driftCents / driftHigh;
    case Setting::realtime:
        return static_cast<float>(factorIndex(d.realtime)) / 4.0f;
    case Setting::render:
        return static_cast<float>(factorIndex(d.render)) / 4.0f;
    case Setting::respondToCcs:
    case Setting::programChanges:
    case Setting::bankSelect:
        return 1.0f;
    case Setting::pickup:
    case Setting::cutoffInHz:
        return 0.0f;
    }
    return 0.0f;
}

int SettingsTable::steps(std::size_t i) const noexcept
{
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
    case Setting::drift:
        return 0;
    case Setting::realtime:
    case Setting::render:
        return static_cast<int>(factors.size());
    case Setting::respondToCcs:
    case Setting::pickup:
    case Setting::programChanges:
    case Setting::bankSelect:
    case Setting::cutoffInHz:
        return 2;
    }
    return 0;
}

juce::String SettingsTable::text(std::size_t i, float value) const
{
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return juce::String(tuneLow + (value * (tuneHigh - tuneLow)), 1) + " Hz";
    case Setting::drift:
        return juce::String(value * driftHigh, 2) + " cents";
    case Setting::realtime:
    case Setting::render:
        return factorText(factors.at(static_cast<std::size_t>(std::lround(value * 4.0f))));
    case Setting::respondToCcs:
    case Setting::pickup:
    case Setting::programChanges:
    case Setting::bankSelect:
    case Setting::cutoffInHz:
        return value >= 0.5f ? "On" : "Off";
    }
    return {};
}

juce::String SettingsTable::name(std::size_t i) const
{
    static const std::array<juce::String, settingCount> names{
        "Master Tuning", "Oscillator Drift", "Real-Time Oversampling", "Render Oversampling", "Respond to CCs",
        "Pick Up Knobs", "Program Changes",  "Bank Select (CC 0)",     "Cutoff in Hz",
    };
    return names.at(i);
}

std::optional<float> SettingsTable::parse(std::size_t i, const juce::String& text) const
{
    const auto v = text.getFloatValue();
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return std::clamp((v - tuneLow) / (tuneHigh - tuneLow), 0.0f, 1.0f);
    case Setting::drift:
        return std::clamp(v / driftHigh, 0.0f, 1.0f);
    case Setting::realtime:
    case Setting::render:
    case Setting::respondToCcs:
    case Setting::pickup:
    case Setting::programChanges:
    case Setting::bankSelect:
    case Setting::cutoffInHz:
        return std::nullopt;
    }
    return std::nullopt;
}

void SettingsTable::begin(std::size_t /*i*/)
{
    pending.reset();
}

void SettingsTable::set(std::size_t i, float value)
{
    const auto s = static_cast<Setting>(i);
    if (s == Setting::realtime || s == Setting::render)
    {
        pending = value;
        return;
    }
    apply(i, value);
}

void SettingsTable::end(std::size_t i)
{
    if (pending.has_value())
    {
        const auto v = pending.value();
        pending.reset();
        apply(i, v);
    }
}

void SettingsTable::apply(std::size_t i, float value)
{
    auto s = processor->settings();
    auto& store = processor->settingsStore();
    const bool on = value >= 0.5f;
    const auto factor = factors.at(static_cast<std::size_t>(std::clamp(std::lround(value * 4.0f), 0L, 4L)));
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        s.masterTuneHz = tuneLow + (value * (tuneHigh - tuneLow));
        processor->setSettings(s);
        break;
    case Setting::drift:
        s.driftCents = value * driftHigh;
        processor->setSettings(s);
        break;
    case Setting::realtime:
        if (s.realtime != factor)
        {
            s.realtime = factor;
            ++factorChanges;
            processor->setSettings(s);
        }
        break;
    case Setting::render:
        if (s.render != factor)
        {
            s.render = factor;
            ++factorChanges;
            processor->setSettings(s);
        }
        break;
    case Setting::respondToCcs:
        (void)store.setRespondToCcs(on);
        break;
    case Setting::pickup:
        (void)store.setPickup(on);
        break;
    case Setting::programChanges:
        (void)store.setProgramChanges(on);
        break;
    case Setting::bankSelect:
        (void)store.setBankSelect(on);
        break;
    case Setting::cutoffInHz:
        (void)processor->setCutoffInHz(on);
        break;
    }
}

// ---------------------------------------------------------------------------
// The page

namespace
{

constexpr std::array<std::string_view, 7> settingsButtons{
    "Save as Default", "Reset Learned CCs", "Choose Folder...", "Default Folder", "Set Current Bank", "Factory", "Done",
};

} // namespace

SettingsPage::SettingsPage(PluginProcessor& p, anoesis::gui::Asker& asker, const anoesis::gui::Theme& theme)
    : processor(&p), ask(&asker), look(&theme), settings(p)
{
    setTitle("Settings");
    const anoesis::gui::Interaction interaction;
    for (std::size_t i = 0; i < settingCount; ++i)
    {
        const auto s = static_cast<Setting>(i);
        std::unique_ptr<anoesis::gui::Control> c;
        if (s == Setting::tuning || s == Setting::drift)
        {
            c = std::make_unique<anoesis::gui::Knob>(settings, i, theme, interaction);
        }
        else if (s == Setting::realtime || s == Setting::render)
        {
            c = std::make_unique<anoesis::gui::Stepper>(settings, i, theme, interaction);
        }
        else
        {
            c = std::make_unique<anoesis::gui::Toggle>(settings, i, theme, interaction);
        }
        addAndMakeVisible(*c);
        controls.push_back(std::move(c));
    }
    controls.at(static_cast<std::size_t>(Setting::tuning))->setCaption("Tuning");
    controls.at(static_cast<std::size_t>(Setting::drift))->setCaption("Drift");
    controls.at(static_cast<std::size_t>(Setting::realtime))->setCaption("Real Time");
    controls.at(static_cast<std::size_t>(Setting::render))->setCaption("Render");
    for (const auto& text : settingsButtons)
    {
        auto b = std::make_unique<juce::TextButton>(juce::String{std::string{text}});
        addAndMakeVisible(*b);
        buttons.push_back(std::move(b));
    }
    button("Save as Default")->onClick = [this]
    {
        (void)processor->saveSettingsAsDefault();
    };
    button("Reset Learned CCs")->onClick = [this]
    {
        (void)processor->settingsStore().resetMidiMap();
    };
    button("Choose Folder...")->onClick = [this]
    {
        ask->chooseFolder("Choose the folder for banks and presets", banks::contentFolder(processor->settingsStore()),
                          [this](const juce::File& f)
                          {
                              if (f != juce::File{})
                              {
                                  (void)processor->settingsStore().setContentFolder(f.getFullPathName().toStdString());
                                  repaint();
                              }
                          });
    };
    button("Default Folder")->onClick = [this]
    {
        (void)processor->settingsStore().setContentFolder({});
    };
    button("Set Current Bank")->onClick = [this]
    {
        const auto f = processor->bankFile();
        (void)processor->settingsStore().setDefaultBank(f == juce::File{} ? std::string{}
                                                                          : f.getFullPathName().toStdString());
    };
    button("Factory")->onClick = [this]
    {
        (void)processor->settingsStore().setDefaultBank({});
    };
    button("Done")->onClick = [this]
    {
        if (onDone)
        {
            onDone();
        }
    };
    setSize(1200, 560);
    (void)update();
}

anoesis::gui::Control& SettingsPage::control(Setting s) const
{
    return *controls.at(static_cast<std::size_t>(s));
}

juce::TextButton* SettingsPage::button(const juce::String& text) const
{
    for (const auto& b : buttons)
    {
        if (b->getButtonText() == text)
        {
            return b.get();
        }
    }
    return nullptr;
}

bool SettingsPage::update()
{
    bool changed = false;
    for (auto& c : controls)
    {
        changed = c->update() || changed;
    }
    return changed;
}

void SettingsPage::resized()
{
    // Four columns: this instance, MIDI, files, display.
    const int colW = (getWidth() - 12) / 4;
    const auto column = [&](int i)
    {
        return juce::Rectangle<int>{6 + (i * colW), 34, colW - 12, getHeight() - 40};
    };
    auto c0 = column(0);
    auto knobs = c0.removeFromTop(64);
    control(Setting::tuning).setBounds(knobs.removeFromLeft(56));
    knobs.removeFromLeft(8);
    control(Setting::drift).setBounds(knobs.removeFromLeft(56));
    c0.removeFromTop(8);
    auto steppers = c0.removeFromTop(44);
    control(Setting::realtime).setBounds(steppers.removeFromLeft(70));
    steppers.removeFromLeft(8);
    control(Setting::render).setBounds(steppers.removeFromLeft(70));
    c0.removeFromTop(10);
    button("Save as Default")->setBounds(c0.removeFromTop(24).removeFromLeft(140));

    auto c1 = column(1);
    for (const auto s : {Setting::respondToCcs, Setting::pickup, Setting::programChanges, Setting::bankSelect})
    {
        control(s).setBounds(c1.removeFromTop(22).removeFromLeft(170));
        c1.removeFromTop(6);
    }
    c1.removeFromTop(6);
    button("Reset Learned CCs")->setBounds(c1.removeFromTop(24).removeFromLeft(160));

    auto c2 = column(2);
    c2.removeFromTop(18); // the folder's path
    auto row = c2.removeFromTop(24);
    button("Choose Folder...")->setBounds(row.removeFromLeft(120));
    row.removeFromLeft(6);
    button("Default Folder")->setBounds(row.removeFromLeft(110));
    c2.removeFromTop(30); // the default bank's name
    row = c2.removeFromTop(24);
    button("Set Current Bank")->setBounds(row.removeFromLeft(120));
    row.removeFromLeft(6);
    button("Factory")->setBounds(row.removeFromLeft(80));

    auto c3 = column(3);
    control(Setting::cutoffInHz).setBounds(c3.removeFromTop(22).removeFromLeft(150));
    button("Done")->setBounds(getWidth() - 96, getHeight() - 34, 84, 26);
}

void SettingsPage::paint(juce::Graphics& g)
{
    const auto& t = *look;
    g.setColour(t.colour.panel);
    g.fillRect(getLocalBounds());
    g.setColour(t.colour.panelEdge);
    g.drawRect(getLocalBounds(), 1);
    const int colW = (getWidth() - 12) / 4;
    g.setFont(t.headingFont());
    const std::array<juce::String, 4> titles{
        "This instance",
        "MIDI (every instance)",
        "Files (every instance)",
        "Display (every instance)",
    };
    for (int i = 0; i < 4; ++i)
    {
        g.setColour(t.colour.heading);
        g.drawText(t.caption(titles.at(static_cast<std::size_t>(i))), 6 + (i * colW), 8, colW - 12, 20,
                   juce::Justification::centredLeft);
        if (i > 0)
        {
            g.setColour(t.colour.panelEdge);
            g.drawVerticalLine(i * colW, 8.0f, static_cast<float>(getHeight() - 8));
        }
    }
    g.setFont(t.valueFont());
    g.setColour(t.colour.value);
    const auto folder = banks::contentFolder(processor->settingsStore());
    g.drawFittedText("Folder: " + folder.getFullPathName(), 6 + (2 * colW), 34, colW - 12, 16,
                     juce::Justification::centredLeft, 1, 0.8f);
    const auto def = settingText(processor->settingsStore().defaultBank());
    g.drawFittedText("Default bank: " +
                         (def.isEmpty() ? juce::String("Factory") : juce::File(def).getFileNameWithoutExtension()),
                     6 + (2 * colW), 34 + 18 + 24 + 10, colW - 12, 16, juce::Justification::centredLeft, 1, 0.8f);
}

} // namespace brutalis
