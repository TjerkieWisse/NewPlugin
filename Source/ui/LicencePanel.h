#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "licence/Licence.h"

// The licence, over the whole window: a card to paste the key into and activate (with Buy, Try it
// free and Find my key); during a free trial, how many kits are left; once bought, which key and
// computer it is, with Deactivate. Close, or a click beside the card, hides it.
class LicencePanel : public juce::Component,
                     private juce::ChangeListener
{
public:
    LicencePanel();
    ~LicencePanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void update();
    void activate();
    juce::Rectangle<int> cardBounds() const;
    juce::Rectangle<int> messageArea() const;

    juce::SharedResourcePointer<kitnap::LicenceService> licence;
    juce::TextEditor keyField;
    juce::TextButton closeButton { "Close" }, activateButton { "Activate" }, buyButton { "Buy KITNAP" },
        tryButton { "Try it free" }, findKeyButton { "Find my key" }, checkButton { "Check now" },
        deactivateButton { "Deactivate this computer" }, manageButton { "Your computers" };

    enum class View { enterKey, trial, licensed, check };
    View view = View::enterKey;
    kitnap::LicenceState shownState = kitnap::LicenceState::none;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LicencePanel)
};
