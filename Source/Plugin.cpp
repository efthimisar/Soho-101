// SOHO-101 (Prisma Audio): VST3 γύρω από το SH-101 του Lemus, με arpeggio, sequencer, πάνελ στο Mac και επτά σελίδες για το S88.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>
#include <array>
#include <atomic>
#include <map>
#include "onex1/engine.h"

using namespace juce;

namespace
{
bool resource (const String& file, const char*& data, int& size)
{
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        if (file == BinaryData::originalFilenames[i])
        {
            data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size);
            return true;
        }
    data = nullptr; size = 0;
    return false;
}
var json (const String& file)
{
    const char* d; int n;
    resource (file, d, n);
    return JSON::parse (String::fromUTF8 (d, n));
}
Image picture (const String& file)
{
    const char* d; int n;
    resource (file, d, n);
    return d != nullptr ? ImageFileFormat::loadFrom (d, (size_t) n) : Image();
}
constexpr double divisions[] = { 0.25, 1.0 / 3, 0.5, 2.0 / 3, 1, 2, 4, 8, 16 };   // LFO SYNC
constexpr double clockBeats[] = { 0, 1, 0.5, 0.25, 0.125 };                        // CLOCK: LFO, 1/4 .. 1/32
constexpr int chunk = 8;
}

struct Spec
{
    String key, name;
    StringArray options;
    float def = 0;
    RangedAudioParameter* param = nullptr;
    bool smooth = false, sound = false;      // sound: το γράφουν οι ήχοι
    float value() const { return param->convertFrom0to1 (param->getValue()); }
};

class Processor : public AudioProcessor, private AsyncUpdater
{
public:
    Processor() : AudioProcessor (BusesProperties().withOutput ("Output", AudioChannelSet::stereo(), true))
    {
        presets = json ("presets.json")["presets"];
        const auto table = json ("params.json");
        for (const auto& p : *table["params"].getArray()) addSpec (p);
        for (size_t i = 0; i < specs.size(); ++i) pending[i] = unset;
        preset = find ("preset"); pitch = find ("pitch"); wheel = find ("mod_wheel"); init = find ("init"); rest = find ("rest");
        hold = find ("hold"); load = find ("load"); play = find ("play");
        for (const char* k : sourceKeys) index.push_back (find (k));
        for (int q = 0; q < 3; ++q) { engines[q].player = &player; engines[q].balanced = q != 2; engines[q].eco = q == 1; }   // AUTO, ECO, HQ
        loadInit();
        handleAsyncUpdate();
    }
    ~Processor() override { cancelPendingUpdate(); }

    std::vector<Spec> specs;
    int find (const String& key) const
    {
        for (size_t i = 0; i < specs.size(); ++i) if (specs[i].key == key) return (int) i;
        jassertfalse;
        return 0;
    }

    void prepareToPlay (double rate, int) override
    {
        hostRate = rate;
        player.prepare (rate);
        for (auto& e : engines) e.prepare (rate, chunk);
        player.allOff (engines[0].keys());
        for (int q = 1; q < 3; ++q) engines[q].allNotesOff();
        current = jlimit (0, 2, roundToInt (value ("quality")));
        setLatencySamples (roundToInt (engines[current].latencySamples()));
        jumpNext = true;
        freePpq = 0;
        gainNow = -1;
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == AudioChannelSet::stereo(); }
    void reset() override
    {
        player.allOff (engines[current].keys());
        push (hold, 0); push (play, 0);
    }

    void processBlock (AudioBuffer<float>& audio, MidiBuffer& midi) override
    {
        ScopedNoDenormals noDenormals;
        const int total = audio.getNumSamples();
        auto* l = audio.getWritePointer (0);
        auto* r = audio.getWritePointer (1);

        double bpm = 120, ppq = 0;
        bool playing = false;
        if (auto* head = getPlayHead())
            if (const auto pos = head->getPosition())
            {
                if (const auto t = pos->getBpm(); t && *t > 0) bpm = *t;
                if (const auto p = pos->getPpqPosition()) { ppq = *p; playing = pos->getIsPlaying(); }
            }
        const double ppqStep = bpm / 60.0 / hostRate;

        const bool jump = jumpNext;
        jumpNext = false;
        auto it = midi.begin();
        int at = 0;
        while (true)
        {
            const double songAt = playing ? ppq + at * ppqStep : freePpq + at * ppqStep;
            update (jump && at == 0, bpm, playing, songAt, ppqStep);
            auto& e = engines[current];
            while (it != midi.end() && (*it).samplePosition <= at) { handle (*it); ++it; }
            if (at >= total) break;
            int end = jmin (total, at + chunk);
            if (it != midi.end()) end = jlimit (at + 1, end, (*it).samplePosition);
            e.render (l + at, end - at, nullptr, 0);
            at = end;
        }
        while (it != midi.end()) { handle (*it); ++it; }
        freePpq += total * ppqStep;
        report();

        // ένταση, velocity και pan, ομαλά ανά δείγμα
        const float gain = value ("output") / 100.0f * (1.0f - value ("velocity") / 100.0f * (1.0f - lastVelocity));
        const float pan = value ("pan") / 100.0f + 0.5f;
        const float k = 1.0f - std::exp (-1.0f / (0.005f * (float) hostRate));
        if (gainNow < 0 || jump) { gainNow = gain; panNow = pan; }
        for (int n = 0; n < total; ++n)
        {
            gainNow += (gain - gainNow) * k;
            panNow += (pan - panNow) * k;
            const float x = l[n] * gainNow;
            l[n] = limit (x * jmin (1.0f, 2.0f - 2.0f * panNow));
            r[n] = limit (x * jmin (1.0f, 2.0f * panNow));
        }
        const uint32 w = scopePos.load (std::memory_order_relaxed);
        for (int n = 0; n < total; ++n) scope[(w + (uint32) n) % scopeSize].store (0.5f * (l[n] + r[n]), std::memory_order_relaxed);
        scopePos.store (w + (uint32) total, std::memory_order_release);
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "SOHO-101"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}

    void getStateInformation (MemoryBlock& out) override
    {
        XmlElement xml ("SOHO101");
        for (size_t i = 0; i < specs.size(); ++i)
            if (! transient ((int) i))
                xml.setAttribute (specs[i].key, (double) now (i));
        {
            const SpinLock::ScopedLockType lock (sequence);
            String s;                       // ένα βήμα: νότα, legato, παύση
            for (int i = 0; i < savedCount; ++i)
                s << saved[(size_t) i].note << ':' << (saved[(size_t) i].legato ? 1 : 0) << ':' << (saved[(size_t) i].rest ? 1 : 0) << ' ';
            xml.setAttribute ("sequence", s.trim());
        }
        copyXmlToBinary (xml, out);
    }
    void setStateInformation (const void* data, int size) override
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr || ! xml->hasTagName ("SOHO101")) return;
        const SpinLock::ScopedLockType lock (loading);
        for (size_t i = 0; i < specs.size(); ++i)
            if (! transient ((int) i) && xml->hasAttribute (specs[i].key))
            {
                // αμέσως στις παραμέτρους: ο host τις διαβάζει μόλις επιστρέψουμε
                pending[i] = unset;
                specs[i].param->setValueNotifyingHost (specs[i].param->convertTo0to1 ((float) xml->getDoubleAttribute (specs[i].key)));
            }
        {
            const SpinLock::ScopedLockType l2 (sequence);
            savedCount = 0;
            for (const auto& t : StringArray::fromTokens (xml->getStringAttribute ("sequence"), " ", ""))
            {
                const auto f = StringArray::fromTokens (t, ":", "");
                if (f.size() == 3 && savedCount < Player::maxSteps)
                    saved[(size_t) savedCount++] = { jlimit (0, 127, f[0].getIntValue()), f[1] == "1", f[2] == "1" };
            }
            sequenceLoaded = true;
            stepsShown = savedCount;
        }
        restored = true;
    }

    static constexpr uint32 scopeSize = 4096;
    std::array<std::atomic<float>, scopeSize> scope {};
    std::atomic<uint32> scopePos { 0 };
    std::atomic<int> stepsShown { 0 };

    void handleAsyncUpdate() override
    {
        for (size_t i = 0; i < specs.size(); ++i)
        {
            float v = pending[i].load();
            if (v == unset) continue;
            // πρώτα η παράμετρος και μετά το σβήσιμο, ώστε το audio thread να μη δει ποτέ την παλιά τιμή
            specs[i].param->setValueNotifyingHost (specs[i].param->convertTo0to1 (v));
            pending[i].compare_exchange_strong (v, unset);
        }
        if (const int lat = latencyWanted.exchange (-1); lat >= 0) setLatencySamples (lat);
    }

private:
    static constexpr float unset = -1000.0f;
    var presets;
    Player player;
    onex1::Engine engines[3];
    int current = 0;
    double hostRate = 44100.0, freePpq = 0;
    std::array<std::atomic<float>, 64> pending {};   // τιμές προς τον host, από το audio thread
    std::array<float, 64> seen {}, smoothed {};
    std::atomic<bool> restored { false };
    std::atomic<int> latencyWanted { -1 };
    SpinLock loading, sequence;
    std::array<Player::Step, Player::maxSteps> saved {};
    int savedCount = 0, savedVersion = 0;
    bool sequenceLoaded = false, jumpNext = true;
    float lastVelocity = 1, gainNow = -1, panNow = 0.5f, bendNow = 0, modNow = 0, loadValue = 0;
    int preset = 0, pitch = 0, wheel = 0, init = 0, rest = 0, hold = 0, load = 0, play = 0;

    // τα controls της μηχανής, με τη σειρά που τα διαβάζει το controls()
    static constexpr const char* sourceKeys[] = {
        "lfo_rate", "lfo_wave", "vco_mod", "pulse_width", "pwm_source", "pulse_level", "saw_level", "sub_level", "noise_level", "sub_mode",
        "vcf_freq", "vcf_res", "vcf_env", "vcf_mod", "vcf_kybd", "vca_mode", "attack", "decay", "sustain", "release", "env_trigger",
        "volume", "tune", "portamento", "porta_mode", "bend_vco", "bend_vcf", "bend_lfo", "mods", "drive", "pwm_mod_source",
        "fm_source", "fm_amount", "lfo_range", "lfo_trig", "tri_level" };
    enum { LfoRate, LfoWave, VcoMod, PulseWidth, PwmSrc, PulseLevel, SawLevel, SubLevel, NoiseLevel, SubModeI, VcfFreq, VcfRes, VcfEnv, VcfMod, VcfKybd,
           VcaModeI, Attack, Decay, Sustain, Release, EnvTrigger, Volume, Tune, Portamento, PortaModeI, BendVco, BendVcf, BendLfo, Mods, Drive,
           PwmMod, FmSource, FmAmount, LfoRange, LfoTrig, TriLevel };
    std::vector<int> index;

    bool transient (int i) const { return i == init || i == rest || i == load || i == play || i == pitch || i == wheel || i == hold; }
    float now (size_t i) const
    {
        const float p = pending[i].load();
        return p != unset ? p : specs[i].value();
    }
    float value (const char* key) const { return now ((size_t) find (key)); }
    void put (int i, float v) { pending[(size_t) i] = v; }
    void push (int i, float v) { if (! approximatelyEqual (now ((size_t) i), v)) { put (i, v); triggerAsyncUpdate(); } }

    sh101::Controls controls() const
    {
        auto v = [this] (int k) { return (double) smoothed[(size_t) index[(size_t) k]]; };
        auto n = [this] (int k) { return roundToInt (smoothed[(size_t) index[(size_t) k]]); };
        auto s = [&] (int k) { return v (k) / 10.0; };
        sh101::Controls c;
        c.lfoRate = s (LfoRate);
        c.lfoWave = sh101::LfoWave (n (LfoWave));
        c.vcoMod = s (VcoMod);
        c.pulseWidth = s (PulseWidth);
        c.pwmSource = sh101::PwmSource (n (PwmSrc));
        c.pulseLevel = s (PulseLevel);
        c.sawLevel = s (SawLevel);
        c.subLevel = s (SubLevel);
        c.noiseLevel = s (NoiseLevel);
        c.subMode = sh101::SubMode (n (SubModeI));
        c.vcfFreq = s (VcfFreq);
        c.vcfRes = s (VcfRes);
        c.vcfEnv = s (VcfEnv);
        c.vcfMod = s (VcfMod);
        c.vcfKybd = s (VcfKybd);
        c.vcaMode = sh101::VcaMode (n (VcaModeI));
        c.attack = s (Attack);
        c.decay = s (Decay);
        c.sustain = s (Sustain);
        c.release = s (Release);
        c.trigger = sh101::Trigger (n (EnvTrigger));
        c.volume = s (Volume);
        c.tune = 0.5 + v (Tune) / 10.0;
        c.portamento = s (Portamento);
        c.portaMode = sh101::PortaMode (n (PortaModeI));
        c.bendVco = s (BendVco);
        c.bendVcf = s (BendVcf);
        c.lfoModDepth = s (BendLfo);
        if (n (Mods) == 0) return c;                 // PURE: το κύκλωμα όπως βγήκε από το εργοστάσιο
        auto& m = c.mods;
        m.drive = 1.0 + 7.0 * s (Drive);
        m.pwmSource = n (PwmMod) == 0 ? sh101::ModPwmSource::Stock : sh101::ModPwmSource (n (PwmMod));
        m.fmSource = sh101::ModFmSource (n (FmSource));
        m.fmAmount = s (FmAmount);
        if (m.fmAmount <= 0) m.fmSource = sh101::ModFmSource::Off;
        constexpr double scale[3] = { 0.25, 1.0, 15.0 };
        m.lfoRateScale = scale[n (LfoRange)];
        m.lfoTrig = n (LfoTrig) != 0;
        m.triLevel = s (TriLevel);
        return c;
    }

    void update (bool jump, double bpm, bool playing, double song, double ppqStep)
    {
        const SpinLock::ScopedTryLockType lock (loading);
        if (! lock.isLocked()) return;
        const bool loaded = restored.exchange (false);      // από αποθηκευμένο project: ο PATCH δεν ξαναγράφει τις τιμές
        jump = jump || loaded;
        const float pre = now ((size_t) preset);
        if (loaded) seen[(size_t) preset] = pre;
        else if (! approximatelyEqual (pre, seen[(size_t) preset])) { seen[(size_t) preset] = pre; loadPreset (roundToInt (pre)); }
        if (now ((size_t) init) > 0.5f) { loadInit(); put (init, 0); triggerAsyncUpdate(); }

        const float k = 1.0f - std::exp (-(float) chunk / (0.008f * (float) hostRate));
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const float v = now (i);
            if (! specs[i].smooth || jump) { smoothed[i] = v; continue; }
            smoothed[i] += (v - smoothed[i]) * k;
            if (std::abs (v - smoothed[i]) < 1.0e-3f) smoothed[i] = v;
        }

        // ποιότητα: άλλη μηχανή, ήδη προετοιμασμένη
        const int quality = jlimit (0, 2, roundToInt (now ((size_t) find ("quality"))));
        if (quality != current)
        {
            player.allOff (engines[current].keys());
            current = quality;
            jump = true;
            latencyWanted = roundToInt (engines[current].latencySamples());
            triggerAsyncUpdate();
        }
        auto& e = engines[current];
        e.setControls (controls());
        e.range = sh101::Range (roundToInt (value ("range")));
        e.transpose = sh101::Transpose (roundToInt (value ("transpose")));

        const bool sync = roundToInt (value ("mods")) && roundToInt (value ("lfo_sync"));
        e.setSync (sync ? divisions[roundToInt (value ("lfo_div"))] : 0.0, bpm, playing, song, hostRate);
        e.setClock (clockBeats[roundToInt (value ("clock"))], song, ppqStep);

        // ρόδες
        const float bendTarget = now ((size_t) pitch), modTarget = now ((size_t) wheel) / 10.0f;
        const float kw = 1.0f - std::exp (-(float) chunk / (0.004f * (float) hostRate));
        bendNow = jump ? bendTarget : bendNow + (bendTarget - bendNow) * kw;
        modNow = jump ? modTarget : modNow + (modTarget - modNow) * kw;
        if (std::abs (bendTarget - bendNow) < 1.0e-4f) bendNow = bendTarget;
        if (std::abs (modTarget - modNow) < 1.0e-4f) modNow = modTarget;
        e.setWheels (bendNow, modNow);

        // arpeggio και sequencer
        {
            const SpinLock::ScopedTryLockType l2 (sequence);
            if (l2.isLocked() && sequenceLoaded)
            {
                sequenceLoaded = false;
                player.setPlay (e.keys(), false);
                player.setLoad (e.keys(), false);
                player.steps = saved;
                player.count = savedCount;
                savedVersion = player.version;
            }
        }
        auto& k2 = e.keys();
        player.transposePanel = roundToInt (value ("transpose"));
        player.legato = now ((size_t) find ("legato")) > 0.5f;
        player.setArp (k2, roundToInt (value ("arp")));
        player.setHold (k2, now ((size_t) hold) > 0.5f);
        // LOAD: συνεχής τιμή, ώστε η σελίδα του S88 να ανανεώνεται σε κάθε βήμα. Στροφή δεξιά = άναμμα, αριστερά = σβήσιμο.
        const float ld = now ((size_t) load);
        if (ld > loadValue + 0.03f && ! player.load) player.setLoad (k2, true);
        else if (ld < loadValue - 0.03f && player.load) player.setLoad (k2, false);
        const bool wantPlay = now ((size_t) play) > 0.5f;
        if (wantPlay != playSeen) { player.setPlay (k2, wantPlay); playSeen = wantPlay; }
        if (now ((size_t) rest) > 0.5f) { player.addRest(); put (rest, 0); triggerAsyncUpdate(); }
    }

    // όσα άλλαξε ο player (ή τα πλήκτρα) πίσω στις παραμέτρους και στην οθόνη
    void report()
    {
        const float ld = player.load ? 0.5f + 0.005f * (float) player.stepPosition() : 0.0f;
        const float shown = now ((size_t) load);
        const bool turned = std::abs (shown - loadValue) > 0.03f && (shown > loadValue) != player.load;   // στροφή που δεν έχει διαβαστεί ακόμη
        if (! turned && ! approximatelyEqual (ld, loadValue)) { loadValue = ld; put (load, ld); triggerAsyncUpdate(); }
        const bool wantPlay = now ((size_t) play) > 0.5f;
        if (wantPlay == playSeen && player.play != playSeen) { playSeen = player.play; push (play, player.play ? 1.0f : 0.0f); }
        if (player.version != savedVersion)
        {
            const SpinLock::ScopedTryLockType l2 (sequence);
            if (l2.isLocked() && ! sequenceLoaded) { saved = player.steps; savedCount = player.count; savedVersion = player.version; }
        }
        stepsShown = player.stepPosition();
    }
    bool playSeen = false;

    void handle (const MidiMessageMetadata& m)
    {
        if (m.numBytes > 3 || m.numBytes < 2) return;
        auto& e = engines[current];
        const int status = m.data[0] & 0xF0;
        if (status == 0x90 && m.numBytes == 3 && m.data[2] > 0) { lastVelocity = (float) m.data[2] / 127.0f; e.noteOn (m.data[1]); return; }
        if (status == 0x80 || status == 0x90) { e.noteOff (m.data[1]); return; }
        if (status == 0xB0 && m.numBytes == 3)
        {
            if (m.data[1] == 1) push (wheel, (float) m.data[2] / 127.0f * 10.0f);
            else if (m.data[1] == 64) push (hold, m.data[2] >= 64 ? 1.0f : 0.0f);
            else if (m.data[1] == 120 || m.data[1] == 123) { player.allOff (e.keys()); playSeen = false; put (hold, 0); put (play, 0); triggerAsyncUpdate(); }
            return;
        }
        if (status == 0xE0 && m.numBytes == 3)
        {
            const int b = ((m.data[2] << 7) | m.data[1]) - 8192;
            push (pitch, (float) b / (b < 0 ? 8192.0f : 8191.0f));
        }
    }
    // Πάνω από -1 dBFS η έξοδος στρογγυλεύει αντί να κόβεται.
    static float limit (float x)
    {
        constexpr float knee = 0.891f;
        const float a = std::abs (x);
        if (! std::isfinite (a)) return 0.0f;
        return a > knee ? std::copysign (knee + (1.0f - knee) * std::tanh ((a - knee) / (1.0f - knee)), x) : x;
    }

    void addSpec (const var& p)
    {
        Spec s;
        s.key = p["key"].toString();
        s.name = p["name"].toString();
        for (const char* k : { "quality", "preset", "init", "pitch", "mod_wheel", "hold", "velocity", "pan", "output", "arp", "clock", "load", "rest", "legato", "play" })
            if (s.key == k) s.sound = true;
        s.sound = ! s.sound;
        if (s.key == "load")
        {
            s.param = new AudioParameterFloat (ParameterID { s.key, 1 }, s.name, NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return v < 0.45f ? String ("Off") : "Step " + String (roundToInt ((v - 0.5f) * 200.0f)).paddedLeft ('0', 2); }));
        }
        else if (auto* o = p["options"].getArray())
        {
            for (const auto& x : *o) s.options.add (x.toString());
            s.def = (float) (int) p["default"];
            s.param = new AudioParameterChoice ({ s.key, 1 }, s.name, s.options, (int) s.def);
        }
        else
        {
            const float lo = (float) p["min"], hi = (float) p["max"];
            s.def = (float) p["default"];
            const int places = hi - lo > 50 ? 0 : hi - lo > 2.5f ? 1 : 2;
            s.param = new AudioParameterFloat (ParameterID { s.key, 1 }, s.name, NormalisableRange<float> (lo, hi), s.def,
                AudioParameterFloatAttributes().withStringFromValueFunction ([places] (float v, int) { return places > 0 ? String (v, places) : String (roundToInt (v)); }));
            s.smooth = true;
        }
        addParameter (s.param);
        specs.push_back (s);
    }

    void loadInit()
    {
        for (size_t i = 0; i < specs.size(); ++i)
            if ((int) i != init && specs[i].key != "quality")
                put ((int) i, specs[i].def);
        seen[(size_t) preset] = 0;
        triggerAsyncUpdate();
    }
    void loadPreset (int n)
    {
        if (n == 0) { loadInit(); return; }           // η θέση 0 του διακόπτη είναι το INIT
        const var values = presets[n - 1]["values"];
        for (size_t i = 0; i < specs.size(); ++i)
        {
            if (! specs[i].sound) continue;
            const Identifier key (specs[i].key);
            put ((int) i, values.hasProperty (key) ? (float) values[key] : specs[i].def);
        }
        triggerAsyncUpdate();
    }
};

#include "Panel.h"

AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
