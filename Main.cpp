#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
using namespace juce;

struct FishProcessor : AudioProcessor
{
    AudioParameterFloat* drive; AudioParameterBool* loud;
    std::atomic<float> lie { 0.0f };
    dsp::Oversampling<float> os { 2, 2, dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true };
    SmoothedValue<float> gain, makeup;

    FishProcessor() : AudioProcessor (BusesProperties().withInput ("In", AudioChannelSet::stereo())
                                                       .withOutput ("Out", AudioChannelSet::stereo()))
    {
        addParameter (drive = new AudioParameterFloat (ParameterID { "drive", 1 }, "Drive", 0.0f, 100.0f, 0.0f));
        addParameter (loud = new AudioParameterBool (ParameterID { "loud", 1 }, "Loud", false));
    }

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    { return l.getMainInputChannelSet() == AudioChannelSet::stereo() && l.getMainOutputChannelSet() == AudioChannelSet::stereo(); }

    void prepareToPlay (double rate, int block) override
    {
        os.initProcessing ((size_t) block); os.reset();
        setLatencySamples (roundToInt (os.getLatencyInSamples()));
        gain.reset (rate * 4, 0.03); makeup.reset (rate * 4, 0.03);
    }
    void releaseResources() override {}

    void processBlock (AudioBuffer<float>& buffer, MidiBuffer&) override
    {
        ScopedNoDenormals noDenormals;
        const float g = Decibels::decibelsToGain (drive->get() * 0.24f);   // up to +24 dB
        gain.setTargetValue (g);
        makeup.setTargetValue (loud->get() ? 1.0f : std::pow (g, -0.7f));

        dsp::AudioBlock<float> block (buffer);
        auto up = os.processSamplesUp (block);
        float peakIn = 0.0f, peakOut = 0.0f;
        constexpr float knee = 0.6f;
        for (size_t i = 0; i < up.getNumSamples(); ++i)
        {
            const float a = gain.getNextValue(), m = makeup.getNextValue();
            for (size_t c = 0; c < up.getNumChannels(); ++c)
            {
                const float in = up.getSample ((int) c, (int) i) * a;
                const float mag = std::abs (in);
                const float out = mag <= knee ? mag : knee + (1.0f - knee) * std::tanh ((mag - knee) / (1.0f - knee));
                peakIn = jmax (peakIn, mag); peakOut = jmax (peakOut, out);
                up.setSample ((int) c, (int) i, std::copysign (out, in) * m);
            }
        }
        os.processSamplesDown (block);

        // how much is being shaved off, 0..1 (12 dB = full whopper)
        const float cut = peakOut > 0.0f ? Decibels::gainToDecibels (peakIn / peakOut) : 0.0f;
        lie = jmax (jlimit (0.0f, 1.0f, cut / 12.0f), lie.load() * 0.93f);
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "Fish Story"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
    void getStateInformation (MemoryBlock& d) override
    { MemoryOutputStream s (d, false); s.writeFloat (drive->get()); s.writeBool (loud->get()); }
    void setStateInformation (const void* data, int size) override
    { MemoryInputStream s (data, (size_t) size, false); *drive = s.readFloat(); *loud = s.readBool(); }
};

struct FishEditor : AudioProcessorEditor, private Timer
{
    FishProcessor& p;
    Slider knob { Slider::RotaryHorizontalVerticalDrag, Slider::TextBoxBelow };
    TextButton loud { "LOUD" };
    SliderParameterAttachment ka; ButtonParameterAttachment ba;
    float size = 0.0f, phase = 0.0f;

    FishEditor (FishProcessor& o) : AudioProcessorEditor (o), p (o), ka (*o.drive, knob), ba (*o.loud, loud)
    {
        knob.setColour (Slider::rotarySliderFillColourId, Colours::orange);
        knob.setNumDecimalPlacesToDisplay (0);
        loud.setClickingTogglesState (true);
        loud.setColour (TextButton::buttonOnColourId, Colours::red);
        addAndMakeVisible (knob); addAndMakeVisible (loud);
        setSize (640, 360); startTimerHz (30);
    }
    void timerCallback() override { size += (p.lie.load() - size) * 0.25f; phase += 0.15f; repaint(); }
    void resized() override { loud.setBounds (550, 12, 70, 28); knob.setBounds (275, 260, 90, 90); }

    void paint (Graphics& g) override
    {
        g.fillAll (Colour (0xff8fd0e8));                                   // sky
        g.setColour (Colour (0xff1d5f8a)); g.fillRect (0, 240, 640, 120);  // lake
        g.setColour (Colour (0xff8a5a30)); g.fillRect (0, 225, 170, 22);   // dock

        g.setColour (Colour (0xffffd9b0)); g.fillEllipse (72, 110, 46, 46);    // head
        g.setColour (Colour (0xff3f7d4a)); g.fillRoundedRectangle (68, 154, 54, 72, 14); // vest
        g.fillEllipse (60, 100, 70, 24); g.fillRoundedRectangle (75, 88, 40, 28, 10);    // bucket hat
        g.setColour (Colours::black); g.fillEllipse (102, 128, 5, 5);
        g.drawLine (112, 180, 210, 70, 4.0f);                                  // rod

        const float w = 40.0f + size * 330.0f, h = w * 0.45f;
        const float x = 200.0f, y = 130.0f + std::sin (phase) * (3.0f + size * 8.0f) - h * 0.3f;
        g.setColour (Colours::white); g.drawLine (210, 70, x + w * 0.08f, y + h * 0.5f, 1.5f);
        g.setColour (Colour (0xff6bbf59).interpolatedWith (Colour (0xffe8552d), size));
        g.fillEllipse (x, y, w, h);
        Path tail; tail.addTriangle (x + w * 0.92f, y + h * 0.5f, x + w * 1.2f, y, x + w * 1.2f, y + h);
        g.fillPath (tail);
        g.setColour (Colours::white); g.fillEllipse (x + w * 0.15f, y + h * 0.22f, h * 0.24f, h * 0.24f);
        g.setColour (Colours::black); g.fillEllipse (x + w * 0.17f, y + h * 0.27f, h * 0.12f, h * 0.12f);

        g.setFont (FontOptions (28.0f, Font::bold)); g.drawText ("FISH STORY", 18, 10, 250, 32, Justification::left);
        const char* label = size < 0.08f ? "TRUTH" : size < 0.4f ? "STRETCHIN'" : size < 0.75f ? "WHOPPER" : "LEGENDARY";
        g.setFont (FontOptions (20.0f, Font::bold)); g.drawText (label, 430, 48, 190, 30, Justification::right);
    }
};

AudioProcessorEditor* FishProcessor::createEditor() { return new FishEditor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FishProcessor(); }
