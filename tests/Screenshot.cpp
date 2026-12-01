// Renders the editor to PNGs: the licence panel (not activated, a failed try, activated), then empty,
// mid-analysis, with a finished kit (pads just hit), at rest, and with the credits open. Built with
// KITNAP_LICENCE_PREVIEW, so activating is only pretended.
// Usage: KitnapScreenshot <audio-file> <output-folder>

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <iostream>

namespace
{
void snap (juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (image, out);
}

void pump (int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (juce::Time::getMillisecondCounter() < end)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
}
} // namespace

int main (int argc, char** argv)
{
    if (argc < 3)
        return 1;

    juce::ScopedJuceInitialiser_GUI gui;
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto audio = cwd.getChildFile (argv[1]);
    const auto out = cwd.getChildFile (argv[2]);
    out.createDirectory();

    auto processor = std::make_unique<KitnapAudioProcessor>();
    processor->prepareToPlay (44100.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
    pump (300);

    // Not activated: the editor opens with the licence panel.
    juce::SharedResourcePointer<kitnap::LicenceService> licence;
    snap (*editor, out.getChildFile ("0-licence.png"));
    licence->activate ("KITNAP-TEST"); // can't reach anyone in this build: shows the error
    pump (100);
    snap (*editor, out.getChildFile ("0-licence-error.png"));
    processor->loadFile (audio);
    std::cout << "Loading a song before activating: " << (processor->getKit().status == KitState::Status::empty ? "refused" : "STARTED")
              << "\n";
    // A free trial with two of its three kits left, and one that's used up.
    licence->previewActivate ("****-71C2F0", "Studio Mac", 3, 1);
    pump (100);
    snap (*editor, out.getChildFile ("0-licence-trial.png"));
    licence->previewActivate ("****-71C2F0", "Studio Mac", 3, 3);
    pump (100);
    snap (*editor, out.getChildFile ("0-licence-trial-over.png"));
    licence->previewActivate ("****-E304DA", "Studio Mac");
    pump (100);
    snap (*editor, out.getChildFile ("0-licence-active.png"));
    if (auto* panel = editor->findChildWithID ("licencePanel"))
        panel->setVisible (false);
    pump (100);
    snap (*editor, out.getChildFile ("1-empty.png"));

    processor->loadFile (audio);
    pump (3000);
    snap (*editor, out.getChildFile ("2-analysing.png"));
    const auto started = juce::Time::getMillisecondCounterHiRes();

    while (processor->getKit().status == KitState::Status::analysing)
        pump (50);
    std::cout << "Analysis took " << juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - started) / 1000 << " s: "
              << processor->getKit().message << "\n";
    pump (2200); // let the reveal animation finish

    // Hit a couple of pads so their glow shows.
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    processor->triggerPad (0);
    processor->triggerPad (2);
    processor->processBlock (buffer, midi);
    std::cout << "Pad hit output peak: " << buffer.getMagnitude (0, buffer.getNumSamples()) << "\n";

    // Let the pad hits ring out, then a MIDI note (GM snare, D1) should play the snare pad.
    for (int i = 0; i < 200; ++i)
    {
        juce::MidiBuffer none;
        processor->processBlock (buffer, none);
    }
    juce::AudioBuffer<float> midiBuffer (2, 512);
    juce::MidiBuffer notes;
    notes.addEvent (juce::MidiMessage::noteOn (10, 38, 0.8f), 100);
    processor->processBlock (midiBuffer, notes);
    std::cout << "MIDI snare peak: " << midiBuffer.getMagnitude (0, 100) << " before note, "
              << midiBuffer.getMagnitude (100, 412) << " after\n";
    pump (60);
    snap (*editor, out.getChildFile ("3-kit.png"));
    pump (1500); // pads back at rest
    snap (*editor, out.getChildFile ("4-kit-rest.png"));
    if (auto* credits = dynamic_cast<juce::Button*> (editor->findChildWithID ("credits")))
    {
        credits->onClick();
        pump (100);
        snap (*editor, out.getChildFile ("5-credits.png"));
    }

    // Round-trip the project state into a fresh instance.
    juce::MemoryBlock state;
    processor->getStateInformation (state);
    const auto restoreStart = juce::Time::getMillisecondCounterHiRes();
    auto restored = std::make_unique<KitnapAudioProcessor>();
    restored->setStateInformation (state.getData(), (int) state.getSize());
    const auto restoreMs = juce::Time::getMillisecondCounterHiRes() - restoreStart;

    auto describe = [] (const KitState& k)
    {
        juce::String d;
        for (auto& v : k.variations)
            d << (int) v.size() << " ";
        return d + "variations, " + juce::String ((int) k.hits.size()) + " hits, " + juce::String ((int) k.overview.size()) + " overview points";
    };
    std::cout << "State size " << state.getSize() / 1024 << " KB, restored in " << juce::roundToInt (restoreMs) << " ms\n"
              << "  original: " << describe (processor->getKit()) << "\n"
              << "  restored: " << describe (restored->getKit()) << "\n";

    editor.reset();
    return 0;
}
