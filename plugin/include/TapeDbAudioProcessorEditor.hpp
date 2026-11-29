#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "TapeDbAudioProcessor.hpp"
#include "CifrotronikaAssets.hpp"

#include <array>
#include <memory>

class TapeDbAudioProcessorEditor : public juce::AudioProcessorEditor,
                                   public juce::Timer,
                                   public juce::ComboBox::Listener,
                                   public juce::Button::Listener,
                                   public juce::FileDragAndDropTarget
{
public:
    explicit TapeDbAudioProcessorEditor(TapeDbAudioProcessor& ownerProcessor);
    ~TapeDbAudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void timerCallback() override;

    void comboBoxChanged(juce::ComboBox* comboBoxThatHasChanged) override;
    void buttonClicked(juce::Button* button) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    class ChassisComponent;
    class TapeKnobSlider;
    class TapeToggleButton;
    class MachinedButton;
    class MainOledComponent;
    class ThdOledComponent;
    class ClipBezelComponent;
    class TransportComponent;
    class RecessedComboLookAndFeel;

    enum class ToggleStyle { led, power };

    static constexpr int logicalWidth = 960;
    static constexpr int closedHeight = 744;
    static constexpr int openHeight = 908;
    static constexpr int drawerHeight = openHeight - closedHeight;

    TapeDbAudioProcessor& processorRef;

    // The chassis keeps a fixed logical coordinate system. A single component
    // transform scales it uniformly when a host resizes the editor.
    std::unique_ptr<ChassisComponent> chassis_;
    std::unique_ptr<RecessedComboLookAndFeel> comboLookAndFeel_;
    juce::Image aluminum1x_;
    juce::Image aluminum2x_;

    std::unique_ptr<TapeKnobSlider> inputGainSlider_;
    std::unique_ptr<TapeKnobSlider> outputGainSlider_;
    std::unique_ptr<TapeKnobSlider> dryWetSlider_;
    std::unique_ptr<TapeKnobSlider> wowFlutterDepthSlider_;
    std::unique_ptr<TapeKnobSlider> noiseLevelSlider_;

    std::unique_ptr<TapeToggleButton> bypassButton_;
    std::unique_ptr<TapeToggleButton> gainMatchButton_;
    std::unique_ptr<TapeToggleButton> wowFlutterButton_;
    std::unique_ptr<TapeToggleButton> noiseButton_;
    std::unique_ptr<TapeToggleButton> azimuthButton_;
    std::unique_ptr<TapeToggleButton> phaseDispersionButton_;
    std::unique_ptr<TapeToggleButton> slewRateButton_;
    std::unique_ptr<TapeToggleButton> transportSyncButton_;
    std::unique_ptr<TapeToggleButton> fixedLatencyButton_;
    std::unique_ptr<TapeToggleButton> flattestLinearButton_;

    juce::ComboBox presetComboBox_;
    juce::ComboBox simProfileComboBox_;
    std::unique_ptr<MachinedButton> previousPresetButton_;
    std::unique_ptr<MachinedButton> nextPresetButton_;
    std::unique_ptr<MachinedButton> gearButton_;
    std::unique_ptr<MachinedButton> drawerCloseButton_;
    std::unique_ptr<MachinedButton> languageRuButton_;
    std::unique_ptr<MachinedButton> languageEnButton_;

    std::unique_ptr<MainOledComponent> mainOled_;
    std::unique_ptr<ThdOledComponent> thdOled_;
    std::unique_ptr<ClipBezelComponent> clipBezel_;
    std::unique_ptr<TransportComponent> transportDisplay_;

    // Attachments are declared after the controls so they are destroyed first.
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inputGainAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outputGainAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> dryWetAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> wowFlutterDepthAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> noiseLevelAttachment_;

    juce::Array<juce::File> presetFiles_;
    std::unique_ptr<juce::FileChooser> fileChooser_;

    float uiScale_{1.0f};
    int logicalHeight_{closedHeight};
    bool drawerOpen_{false};
    bool vuSourceIsOutput_{true};
    bool hostPlaying_{false};
    bool hostRecording_{false};
    bool isUpdatingProfile_{false};

    Cifrotronika::Language language_{Cifrotronika::Language::en};
    int speedAssetIndex_{-1};
    int lastProfileIndex_{-1};
    juce::String lastCurrentPresetPath_;

    // Meter ballistics and UI-only peak/clip holds.
    double lastTimerTimeMs_{-1.0};
    float displayedInPeakL_{-100.0f};
    float displayedInPeakR_{-100.0f};
    float displayedOutPeakL_{-100.0f};
    float displayedOutPeakR_{-100.0f};
    float heldInPeakL_{-100.0f};
    float heldInPeakR_{-100.0f};
    float heldOutPeakL_{-100.0f};
    float heldOutPeakR_{-100.0f};
    float displayedInVuL_{-20.0f};
    float displayedInVuR_{-20.0f};
    float displayedOutVuL_{-20.0f};
    float displayedOutVuR_{-20.0f};
    float displayedThd_{0.0f};
    float inputClipHoldL_{0.0f};
    float inputClipHoldR_{0.0f};

    // All strings used by paint are prepared outside paint.
    juce::String infoBadgeText_;
    juce::String engineModeText_;
    juce::String profileSummaryText_;
    juce::String profileBadgeText_;
    juce::String noTapeText_;
    juce::String customPresetText_;
    juce::String machineCodeMenuText_;
    juce::String chooserTitleText_;
    juce::String closeDrawerText_;
    juce::String inOledLabelText_;
    juce::String outOledLabelText_;
    juce::String channelLeftText_;
    juce::String channelRightText_;
    juce::String thdLabelText_;
    juce::String vuStatusText_;
    juce::String calibrationText_;
    juce::String bypassedText_;
    juce::String inPeakLText_;
    juce::String inPeakRText_;
    juce::String outPeakLText_;
    juce::String outPeakRText_;
    juce::String thdValueText_;
    juce::String wowReadoutText_;
    juce::String noiseReadoutText_;
    std::array<juce::String, 6> advancedTitleTexts_;
    std::array<juce::String, 6> advancedDescriptionTexts_;

    void createControls();
    void configureKnob(TapeKnobSlider& knob,
                       const juce::String& parameterID,
                       Cifrotronika::ImageAsset asset,
                       const juce::String& title);
    void configureToggle(TapeToggleButton& toggle,
                         const juce::String& parameterID,
                         ToggleStyle style,
                         const juce::String& title);
    void attachToggle(TapeToggleButton& toggle, const juce::String& parameterID);

    void layoutControls();
    void updateScaledLayout();
    void setDrawerOpen(bool shouldOpen);
    void refreshPresetList();
    void loadPresetAt(int zeroBasedIndex);
    void browseForCustomPreset();
    void showMachineCodeDialog();
    void selectSimulationProfile(int zeroBasedIndex);
    void markSimulationProfileCustom();
    void syncSimulationProfileCombo();
    void updateLanguage();
    void updateProfileText();
    void updateTelemetryText();
    void updateMeters(float dt);
    void resetClipIndicators();
    void toggleVuSource();

    void paintChassis(juce::Graphics& g);
    void paintMainOled(juce::Graphics& g);
    void paintThdOled(juce::Graphics& g);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TapeDbAudioProcessorEditor)
};
