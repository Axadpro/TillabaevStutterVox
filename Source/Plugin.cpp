#include <juce_audio_utils/juce_audio_utils.h>
using namespace juce;

class StutterVox : public AudioProcessor
{
public:
    StutterVox()
        : AudioProcessor(BusesProperties().withInput("In", AudioChannelSet::stereo())
                                          .withOutput("Out", AudioChannelSet::stereo())),
          state(*this, nullptr, "P", layout()) {}

    static AudioProcessorValueTreeState::ParameterLayout layout()
    {
        AudioProcessorValueTreeState::ParameterLayout l;
        l.add(std::make_unique<AudioParameterBool>(ParameterID{"on",1}, "Stutter", false));
        l.add(std::make_unique<AudioParameterChoice>(ParameterID{"rate",1}, "Rate",
              StringArray{"1/4","1/8","1/16","1/32","1/64"}, 2));
        l.add(std::make_unique<AudioParameterFloat>(ParameterID{"gate",1}, "Gate", 0.1f, 1.0f, 0.9f));
        l.add(std::make_unique<AudioParameterInt>(ParameterID{"pitch",1}, "Pitch step", -12, 12, 0));
        l.add(std::make_unique<AudioParameterBool>(ParameterID{"rev",1}, "Reverse", false));
        l.add(std::make_unique<AudioParameterFloat>(ParameterID{"smooth",1}, "Smooth ms", 0.5f, 20.0f, 3.0f));
        l.add(std::make_unique<AudioParameterFloat>(ParameterID{"mix",1}, "Mix", 0.0f, 1.0f, 1.0f));
        return l;
    }

    void prepareToPlay(double sr, int) override
    {
        rate = sr;
        loop.setSize(2, (int) (sr * 4.0));
        loop.clear();
        pos = repeat = length = 0;
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& b) const override
    {
        auto out = b.getMainOutputChannelSet();
        return out == b.getMainInputChannelSet()
            && (out == AudioChannelSet::mono() || out == AudioChannelSet::stereo());
    }

    void processBlock(AudioBuffer<float>& buf, MidiBuffer&) override
    {
        ScopedNoDenormals noDenormals;
        auto value = [this](const char* id) { return state.getRawParameterValue(id)->load(); };

        double bpm = 120.0;
        if (auto* head = getPlayHead())
            if (auto p = head->getPosition())
                bpm = p->getBpm().orFallback(120.0);

        const double beats[] = { 1.0, 0.5, 0.25, 0.125, 0.0625 };
        const int len = jlimit(64, loop.getNumSamples(),
                               (int) (beats[(int) value("rate")] * 60.0 / jmax(20.0, bpm) * rate));

        if (value("on") < 0.5f) { length = 0; return; }
        if (len != length) { length = len; pos = repeat = 0; }

        const float gate = value("gate"), mix = value("mix");
        const bool reverse = value("rev") > 0.5f;
        const int step = (int) value("pitch");
        const int fade = jlimit(1, length / 2, (int) (value("smooth") * 0.001 * rate));
        const int channels = jmin(2, buf.getNumChannels());

        for (int i = 0; i < buf.getNumSamples(); ++i)
        {
            const double ratio = std::pow(2.0, jlimit(-24, 24, step * repeat) / 12.0);
            double read = std::fmod(pos * ratio, (double) length);
            if (reverse) read = length - 1 - read;

            const int a = (int) read, b = (a + 1) % length;
            const float frac = (float) (read - a);
            const int open = jmax(1, (int) (length * gate));
            const float env = pos < open ? jmin(1.0f, pos / (float) fade, (open - pos) / (float) fade) : 0.0f;

            for (int ch = 0; ch < channels; ++ch)
            {
                const float in = buf.getSample(ch, i);
                if (repeat == 0) { loop.setSample(ch, pos, in); continue; } // yozib olish
                const float s = loop.getSample(ch, a) * (1.0f - frac) + loop.getSample(ch, b) * frac;
                buf.setSample(ch, i, in * (1.0f - mix) + s * env * mix);
            }

            if (++pos >= length) { pos = 0; ++repeat; }
        }
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "Tillabaev Stutter Vox"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    void getStateInformation(MemoryBlock& d) override
    {
        if (auto xml = state.copyState().createXml()) copyXmlToBinary(*xml, d);
    }
    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size)) state.replaceState(ValueTree::fromXml(*xml));
    }

public:
    AudioProcessorValueTreeState state;
private:
    AudioBuffer<float> loop;
    double rate = 44100.0;
    int pos = 0, repeat = 0, length = 0;
};

// Silver interfeys: katta STUTTER tugmasi, Rate tugmalari, dumaloq boshqaruvlar
class Editor : public AudioProcessorEditor, private Timer
{
public:
    Editor(StutterVox& p) : AudioProcessorEditor(p), proc(p)
    {
        const Colour ink(0xff1d2127), face(0xffe4e7eb);
        auto style = [&](TextButton& b)
        {
            b.setColour(TextButton::buttonColourId, face);
            b.setColour(TextButton::buttonOnColourId, ink);
            b.setColour(TextButton::textColourOffId, ink);
            b.setColour(TextButton::textColourOnId, Colours::white);
            addAndMakeVisible(b);
        };
        const char* rates[] = { "1/4", "1/8", "1/16", "1/32", "1/64" };
        for (int k = 0; k < 5; ++k)
        {
            rate[k].setButtonText(rates[k]);
            style(rate[k]);
            rate[k].onClick = [this, k]
            {
                auto* param = proc.state.getParameter("rate");
                param->beginChangeGesture();
                param->setValueNotifyingHost(k / 4.0f);
                param->endChangeGesture();
            };
        }
        hold.setButtonText("STUTTER");
        reverse.setButtonText("REVERSE");
        for (auto* b : { &hold, &reverse }) { style(*b); b->setClickingTogglesState(true); }
        holdAttach = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment>(p.state, "on", hold);
        revAttach = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment>(p.state, "rev", reverse);

        const char* ids[] = { "gate", "pitch", "smooth", "mix" };
        for (int k = 0; k < 4; ++k)
        {
            auto& s = knob[k];
            s.setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle(Slider::TextBoxBelow, false, 80, 20);
            s.setColour(Slider::rotarySliderFillColourId, ink);
            s.setColour(Slider::rotarySliderOutlineColourId, Colour(0xff9ba2ab));
            s.setColour(Slider::thumbColourId, Colours::white);
            s.setColour(Slider::textBoxTextColourId, ink);
            s.setColour(Slider::textBoxOutlineColourId, Colours::transparentBlack);
            addAndMakeVisible(s);
            attach[k] = std::make_unique<AudioProcessorValueTreeState::SliderAttachment>(p.state, ids[k], s);
        }
        knob[0].textFromValueFunction = [](double v) { return String(roundToInt(v * 100)) + " %"; };
        knob[1].textFromValueFunction = [](double v) { return String(roundToInt(v)) + " st"; };
        knob[2].textFromValueFunction = [](double v) { return String(v, 1) + " ms"; };
        knob[3].textFromValueFunction = knob[0].textFromValueFunction;
        for (auto& s : knob) s.updateText();
        setSize(560, 400);
        startTimerHz(30);
    }

    void paint(Graphics& g) override
    {
        const Colour ink(0xff1d2127);
        g.setGradientFill(ColourGradient(Colour(0xfff5f6f8), 0, 0, Colour(0xffaab0b9), 0, 400, false));
        g.fillAll();
        g.setColour(ink);
        g.setFont(FontOptions(22.0f, Font::bold));
        g.drawText("TILLABAEV STUTTER VOX", 0, 14, 560, 28, Justification::centred);

        // Displey: har bir ustun bitta takror
        g.fillRoundedRectangle(20.0f, 52.0f, 520.0f, 80.0f, 10.0f);
        const int count = 4 << (int) proc.state.getRawParameterValue("rate")->load() / 2;
        const float gate = proc.state.getRawParameterValue("gate")->load();
        const float width = 500.0f / count;
        for (int k = 0; k < count; ++k)
        {
            const bool lit = hold.getToggleState() && k == (tick / 3) % count;
            g.setColour(lit ? Colours::white : Colour(0xff8d949e));
            g.fillRoundedRectangle(30.0f + k * width, 64.0f, jmax(3.0f, (width - 4.0f) * gate), 56.0f, 3.0f);
        }

        g.setColour(ink);
        g.setFont(FontOptions(13.0f, Font::bold));
        const char* names[] = { "GATE", "PITCH STEP", "SMOOTH", "MIX" };
        for (int k = 0; k < 4; ++k)
            g.drawText(names[k], 30 + k * 130, 252, 110, 18, Justification::centred);
    }

    void resized() override
    {
        for (int k = 0; k < 5; ++k) rate[k].setBounds(20 + k * 105, 146, 100, 34);
        hold.setBounds(20, 190, 390, 48);
        reverse.setBounds(420, 190, 120, 48);
        for (int k = 0; k < 4; ++k) knob[k].setBounds(30 + k * 130, 272, 110, 112);
    }

private:
    void timerCallback() override
    {
        const int current = (int) proc.state.getRawParameterValue("rate")->load();
        for (int k = 0; k < 5; ++k) rate[k].setToggleState(k == current, dontSendNotification);
        ++tick;
        repaint();
    }
    StutterVox& proc;
    TextButton hold, reverse, rate[5];
    Slider knob[4];
    std::unique_ptr<AudioProcessorValueTreeState::ButtonAttachment> holdAttach, revAttach;
    std::unique_ptr<AudioProcessorValueTreeState::SliderAttachment> attach[4];
    int tick = 0;
};

AudioProcessorEditor* StutterVox::createEditor() { return new Editor(*this); }

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StutterVox(); }
