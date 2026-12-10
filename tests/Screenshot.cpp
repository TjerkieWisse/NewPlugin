// Renders the editor to PNGs: the licence panel (not activated, a failed try, activated), then empty,
// mid-analysis, with a finished kit (pads just hit), at rest, and with the credits open. Built with
// KITNAP_LICENCE_PREVIEW, so activating is only pretended.
// Usage: KitnapScreenshot <audio-file> <output-folder>
//        (or --trial-busy, --pad-drop or --stress, below)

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

// --stress <audio-file> <drops>: drops the file on the editor again and again while it's being
// analysed (every few seconds, mid AI run), then lets the last one finish.
int stress (const juce::File& audio, int drops)
{
    auto processor = std::make_unique<KitnapAudioProcessor>();
    processor->prepareToPlay (44100.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
    juce::SharedResourcePointer<kitnap::LicenceService> licence;
    licence->previewActivate ("****-E304DA", "Studio Mac");
    for (int i = 0; i < drops; ++i)
    {
        const auto dropped = juce::Time::getMillisecondCounter();
        processor->loadFile (audio);
        if (i % 2 == 0)
        {
            pump (1500 + (i % 3) * 2500); // early: while the model loads
        }
        else
        {
            // Late: in the middle of a model run (the separation is past its first chunk).
            while (processor->getProgress() < 0.12f && juce::Time::getMillisecondCounter() - dropped < 300000)
                pump (20);
            pump (700);
        }
        std::cout << "drop " << i + 1 << " after " << (juce::Time::getMillisecondCounter() - dropped) / 1000.0
                  << " s, progress " << juce::roundToInt (processor->getProgress() * 100) << "%\n" << std::flush;
    }
    const auto started = juce::Time::getMillisecondCounter();
    while (processor->getKit().status == KitState::Status::analysing && juce::Time::getMillisecondCounter() - started < 600000)
        pump (50);
    std::cout << "Last one: " << processor->getKit().message << "\n";

    // Closing KITNAP in the middle of a model run: it stops within moments.
    processor->loadFile (audio);
    while (processor->getProgress() < 0.12f)
        pump (20);
    pump (700);
    const auto closing = juce::Time::getMillisecondCounterHiRes();
    editor.reset();
    processor.reset();
    std::cout << "Closed mid-analysis in " << juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - closing) << " ms\n";
    return 0;
}

// --trial-busy <audio-file> <output-folder>: during a free trial, a song dropped while a trial kit is
// being made is ignored (stopping that kit would waste it), and the card says so.
int trialBusy (const juce::File& audio, const juce::File& out)
{
    out.createDirectory();
    auto processor = std::make_unique<KitnapAudioProcessor>();
    processor->prepareToPlay (44100.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
    juce::SharedResourcePointer<kitnap::LicenceService> licence;
    licence->previewActivate ("****-E304DA", "Studio Mac");
    processor->loadFile (audio); // (a trial kit is counted online first; this build can't, so it starts licensed)
    licence->previewActivate ("****-71C2F0", "Studio Mac", 3, 1);
    if (auto* panel = editor->findChildWithID ("licencePanel"))
        panel->setVisible (false);
    pump (3000);
    snap (*editor, out.getChildFile ("trial-analysing.png"));

    const auto other = out.getChildFile ("Another Song.wav");
    audio.copyFileTo (other);
    const auto before = processor->getProgress();
    if (auto* target = dynamic_cast<juce::FileDragAndDropTarget*> (editor.get()))
        target->filesDropped ({ other.getFullPathName() }, 400, 150);
    processor->loadFile (other);
    pump (200);
    snap (*editor, out.getChildFile ("trial-drop-ignored.png"));
    const bool kept = processor->getKit().sourceName == audio.getFileNameWithoutExtension()
                   && processor->getKit().status == KitState::Status::analysing && processor->getProgress() >= before;
    std::cout << "Song dropped during a trial kit: " << (kept ? "ignored" : "REPLACED THE KIT") << "\n";

    while (processor->getKit().status == KitState::Status::analysing)
        pump (50);
    pump (100);
    std::cout << "Trial kit: " << processor->getKit().message << "; another song can go in now: "
              << (processor->isMakingTrialKit() ? "NO" : "yes") << "\n";
    other.deleteFile();
    return kept && ! processor->isMakingTrialKit() ? 0 : 1;
}

// --pad-drop <audio-file> <output-folder>: a pad dragged out of KITNAP and let go over KITNAP itself
// (a quick tap that turned into a drag) is ignored, while a copy of it elsewhere still loads as a song.
int padDrop (const juce::File& audio, const juce::File& out)
{
    out.createDirectory();
    auto processor = std::make_unique<KitnapAudioProcessor>();
    processor->prepareToPlay (44100.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
    juce::SharedResourcePointer<kitnap::LicenceService> licence;
    licence->previewActivate ("****-E304DA", "Studio Mac");
    processor->loadFile (audio);
    while (processor->getKit().status == KitState::Status::analysing)
        pump (50);
    const auto kitName = processor->getKit().sourceName;
    std::cout << "Kit: " << processor->getKit().message << "\n";

    auto* target = dynamic_cast<juce::FileDragAndDropTarget*> (editor.get());
    const auto pad = processor->writePadToFile (0, KitnapAudioProcessor::padDragFolder());
    if (target == nullptr || ! pad.existsAsFile())
        return 1;
    const bool wanted = target->isInterestedInFileDrag ({ pad.getFullPathName() });
    target->filesDropped ({ pad.getFullPathName() }, 400, 150);
    pump (300);
    const bool kept = processor->getKit().status == KitState::Status::ready && processor->getKit().sourceName == kitName;
    std::cout << "Pad dropped on KITNAP: " << (! wanted && kept ? "ignored" : "LOADED AS A SONG") << "\n";

    const auto copy = out.getChildFile ("Pad copy.wav");
    pad.copyFileTo (copy);
    const bool copyWanted = target->isInterestedInFileDrag ({ copy.getFullPathName() });
    std::cout << "The same file from another folder: " << (copyWanted ? "accepted" : "REFUSED") << "\n";
    copy.deleteFile();
    return ! wanted && kept && copyWanted ? 0 : 1;
}

int main (int argc, char** argv)
{
    if (argc < 3)
        return 1;

    juce::ScopedJuceInitialiser_GUI gui;
    if (juce::String (argv[1]) == "--pad-drop" && argc >= 4)
        return padDrop (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]),
                        juce::File::getCurrentWorkingDirectory().getChildFile (argv[3]));
    if (juce::String (argv[1]) == "--trial-busy" && argc >= 4)
        return trialBusy (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]),
                          juce::File::getCurrentWorkingDirectory().getChildFile (argv[3]));
    if (juce::String (argv[1]) == "--stress" && argc >= 4)
        return stress (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]), juce::String (argv[3]).getIntValue());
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
