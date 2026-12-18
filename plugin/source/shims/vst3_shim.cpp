// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The VST3 shim's entry point (docs/interop/host-bridge.md#as-built). The
// plugin's VST3 target compiles JUCE's wrapper with GetPluginFactory renamed
// to juceVst3GetPluginFactory (a compile definition: no JUCE file changes), so
// the module's entry point is this one, which wraps JUCE's factory.
//
// JUCE's factory needs no declaration here: the SDK's ipluginbase.h, included
// through vst3_proxies.hpp while the rename is in force, declares it under the
// new name. A second one is redundant, which GCC rejects (-Wredundant-decls).
#include "vst3_proxies.hpp"

#undef GetPluginFactory

// NOLINTNEXTLINE(readability-identifier-naming): the VST3 entry point's C name
extern "C" SMTG_EXPORT_SYMBOL Steinberg::IPluginFactory* PLUGIN_API GetPluginFactory()
{
    return new brutalis::shim::vst3::FactoryProxy(juceVst3GetPluginFactory());
}
