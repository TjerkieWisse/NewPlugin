#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ui/CreditsPanel.h"
#include "ui/LicencePanel.h"
#include "ui/PadComponent.h"
#include "ui/WaveformView.h"

class KitnapLookAndFeel : public juce::LookAndFeel_V4
{
public:
    KitnapLookAndFeel();
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
};

class KitnapAudioProcessorEditor : public juce::AudioProcessorEditor,
                                   public juce::FileDragAndDropTarget,
                                   private juce::ChangeListener,
                                   private juce::Timer
{
public:
    explicit KitnapAudioProcessorEditor (KitnapAudioProcessor&);
    ~KitnapAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void refreshPads();
    void browseForFile();
    bool isSong (const juce::File&) const;
    bool licensedOrAsk();
    bool trialKitBusy();
    void updateLicenceButton();
    void exportKit();
    void dragPadOut (int pad);
    void paintBackground (juce::Graphics&);
    juce::Rectangle<int> volumeTile() const;

    KitnapAudioProcessor& processor;
    KitnapLookAndFeel lookAndFeel;

    WaveformView waveform;
    std::vector<std::unique_ptr<PadComponent>> pads;
    juce::TextButton loadButton { "Load" }, exportButton { "Export kit" }, creditsButton { "Credits" },
        licenceButton { "Licence" };
    juce::TooltipWindow tooltips { this };
    juce::Slider volume;
    juce::AudioProcessorValueTreeState::SliderAttachment volumeAttachment;
    CreditsPanel credits;
    LicencePanel licencePanel;
    juce::SharedResourcePointer<kitnap::LicenceService> licence;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::Drawable> logo;
    juce::Image background;
    float backgroundScale = 0.0f;
    double lastTick = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KitnapAudioProcessorEditor)
};
