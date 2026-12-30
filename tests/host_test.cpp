// Δοκιμές ολόκληρου του plugin χωρίς DAW:  ./soho101_test <φάκελος εξόδου>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/Plugin.cpp"
#include <cstdio>
#include <complex>
#include <set>

static int failures = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (! ok_) ++failures; printf ("%s ", ok_ ? "PASS" : "FAIL"); printf (__VA_ARGS__); printf ("\n"); } while (0)

struct Head : juce::AudioPlayHead
{
    double ppq = 0, bpm = 120; bool playing = false;
    Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setBpm (bpm); i.setPpqPosition (ppq); i.setIsPlaying (playing); return i; }
};
struct Rig
{
    std::unique_ptr<Processor> p { new Processor() };
    double rate; int block;
    Rig (double r = 48000, int b = 256) : rate (r), block (b) { p->setRateAndBufferSizeDetails (r, b); p->prepareToPlay (r, b); }
    std::vector<float> run (double seconds, std::vector<std::pair<int, MidiMessage>> ev = {}, bool randomBlocks = false, std::vector<float>* right = nullptr, std::function<void (int)> each = {})
    {
        const int total = (int) (seconds * rate);
        std::vector<float> out; Random rnd (7);
        for (int at = 0; at < total;)
        {
            const int n = jmin (total - at, randomBlocks ? rnd.nextInt (block) + 1 : block);
            AudioBuffer<float> a (2, n); a.clear(); MidiBuffer m;
            for (auto& e : ev) if (e.first >= at && e.first < at + n) m.addEvent (e.second, e.first - at);
            if (each) each (at);
            p->processBlock (a, m);
            p->handleAsyncUpdate();
            out.insert (out.end(), a.getReadPointer (0), a.getReadPointer (0) + n);
            if (right) right->insert (right->end(), a.getReadPointer (1), a.getReadPointer (1) + n);
            at += n;
        }
        return out;
    }
    void set (const String& k, float v) { auto& s = p->specs[(size_t) p->find (k)]; s.param->setValueNotifyingHost (s.param->convertTo0to1 (v)); }
    float get (const String& k) { return p->specs[(size_t) p->find (k)].value(); }
};
static std::pair<int, MidiMessage> on (int n, int at = 0) { return { at, MidiMessage::noteOn (1, n, (uint8) 100) }; }
static std::pair<int, MidiMessage> off (int n, int at) { return { at, MidiMessage::noteOff (1, n) }; }
static float peak (const std::vector<float>& x, size_t from = 0, size_t to = 0) { float m = 0; if (! to) to = x.size(); for (size_t i = from; i < to; ++i) m = jmax (m, std::abs (x[i])); return m; }
static bool finite (const std::vector<float>& x) { for (float v : x) if (! std::isfinite (v)) return false; return true; }
static double db (double v) { return 20 * std::log10 (v + 1e-12); }

// συχνότητα από τα ανοδικά περάσματα
static double pitchOf (const std::vector<float>& x, double rate, size_t from)
{
    double first = -1, last = 0; int n = 0; bool armed = false; const float h = peak (x, from) * 0.3f;
    for (size_t i = from + 1; i < x.size(); ++i)
    {
        if (x[i] < -h) armed = true;
        if (armed && x[i - 1] <= 0 && x[i] > 0) { const double t = (double) i - 1 + x[i - 1] / (x[i - 1] - x[i]); if (first < 0) first = t; else ++n; last = t; armed = false; }
    }
    return n > 0 ? rate * n / (last - first) : 0;
}
// φάσμα με παράθυρο Blackman-Harris
static std::vector<double> spectrum (const std::vector<float>& x, size_t from, int order)
{
    const int n = 1 << order; std::vector<std::complex<double>> a ((size_t) n);
    for (int i = 0; i < n; ++i) { const double t = MathConstants<double>::twoPi * i / (n - 1); a[(size_t) i] = x[from + (size_t) i] * (0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t)); }
    for (int i = 1, j = 0; i < n; ++i) { int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap (a[(size_t) i], a[(size_t) j]); }
    for (int len = 2; len <= n; len <<= 1)
        for (int i = 0; i < n; i += len)
            for (int k = 0; k < len / 2; ++k)
            {
                const auto w = std::polar (1.0, -MathConstants<double>::twoPi * k / len);
                const auto u = a[(size_t) (i + k)], v = a[(size_t) (i + k + len / 2)] * w;
                a[(size_t) (i + k)] = u + v; a[(size_t) (i + k + len / 2)] = u - v;
            }
    std::vector<double> m ((size_t) n / 2);
    for (int i = 0; i < n / 2; ++i) m[(size_t) i] = std::norm (a[(size_t) i]);
    return m;
}
// ενέργεια εκτός αρμονικών προς συνολική (dB) και η δυνατότερη ξένη κορυφή προς τη θεμελιώδη
static std::pair<double, double> alias (const std::vector<float>& x, double rate, double f0)
{
    const int order = 16, n = 1 << order; const auto s = spectrum (x, x.size() - (size_t) n, order);
    double total = 0, bad = 0, worst = 0, fund = 0;
    for (int i = (int) (30 * n / rate); i < (int) (jmin (20000.0, rate * 0.45) * n / rate); ++i)
    {
        const double f = i * rate / n, h = std::round (f / f0);
        total += s[(size_t) i];
        if (h >= 1 && std::abs (f - h * f0) < 8 * rate / n) { if (h == 1) fund = jmax (fund, s[(size_t) i]); }
        else { bad += s[(size_t) i]; worst = jmax (worst, s[(size_t) i]); }
    }
    return { 10 * std::log10 (bad / total + 1e-20), 10 * std::log10 (worst / fund + 1e-20) };
}
static void wav (const File& f, const std::vector<float>& l, const std::vector<float>& r, double rate)
{
    f.deleteFile(); AudioBuffer<float> b (2, (int) l.size());
    b.copyFrom (0, 0, l.data(), (int) l.size()); b.copyFrom (1, 0, r.data(), (int) r.size());
    WavAudioFormat fmt;
    std::unique_ptr<AudioFormatWriter> w (fmt.createWriterFor (new FileOutputStream (f), rate, 2, 24, {}, 0));
    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}


using Ev = std::vector<std::pair<int, MidiMessage>>;
static double semis (double f, double ref) { return 12 * std::log2 (f / ref); }
// καθαρός ήχος για μέτρηση ύψους: μόνο πριονωτό, ανοιχτό φίλτρο
static void clean (Rig& r) { r.set ("sub_level", 0); r.set ("vcf_freq", 10); r.set ("vcf_res", 0); r.set ("vcf_env", 0); r.set ("vcf_kybd", 0); r.set ("vca_mode", 1); }
static double pitchIn (const std::vector<float>& x, double rate, double a, double b)
{
    std::vector<float> s (x.begin() + (int) (a * rate), x.begin() + (int) (b * rate));
    return peak (s) < 0.02f ? 0.0 : pitchOf (s, rate, 0);
}
// «εικόνα» του ήχου: ενέργεια ανά συχνότητα σε διαδοχικά κομμάτια
static std::vector<double> picture_ (const std::vector<float>& x)
{
    std::vector<double> v;
    for (size_t at = 0; at + 4096 <= x.size(); at += 4096)
    {
        std::vector<float> s (x.begin() + (long) at, x.begin() + (long) at + 4096);
        for (double m : spectrum (s, 0, 12)) v.push_back (std::sqrt (m));
    }
    return v;
}
static double distance (const std::vector<double>& a, const std::vector<double>& b)
{
    double d = 0, s = 1e-9;
    for (size_t i = 0; i < a.size(); ++i) { d += std::abs (a[i] - b[i]); s += a[i] + b[i]; }
    return d / s;
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui;
    const File outDir (argc > 1 ? String (argv[1]) : String ("/tmp/soho101-test"));
    outDir.createDirectory();
    const double rates[] = { 44100, 48000, 88200, 96000 };
    const char* qn[] = { "AUTO", "ECO", "HQ" };

    // 1. INIT από την αρχή
    {
        Rig r; r.run (0.05);
        CHECK (r.get ("preset") == 0 && r.get ("saw_level") > 9.9f && r.get ("quality") == 0 && r.get ("play") == 0 && r.get ("arp") == 0 && r.get ("hold") == 0, "INIT στο άνοιγμα, ποιότητα AUTO");
        CHECK (peak (r.run (0.5)) < 1e-4, "σιωπή χωρίς νότα");
    }
    // 2. συχνότητες δειγματοληψίας και μεγέθη block
    for (double rate : rates)
        for (int block : { 1, 16, 32, 63, 128, 512, 4096 })
        {
            Rig r (rate, block); clean (r); r.set ("vca_mode", 0);
            auto x = r.run (2.0, { on (69, 100), off (69, (int) (0.8 * rate)) }, block > 16);
            const double f = pitchIn (x, rate, 0.2, 0.7), cents = 1200 * std::log2 (f / 440.0);
            CHECK (finite (x) && std::abs (cents) < 8 && peak (x) > 0.05 && peak (x, x.size() - (size_t) (0.05 * rate)) < 0.01,
                   "%.0f Hz block %4d: %+.2f cents, peak %.1f dB", rate, block, cents, db (peak (x)));
        }
    // 3. καθυστέρηση
    for (double rate : rates)
        for (int q = 0; q < 3; ++q)
        {
            Rig r (rate, 512); r.set ("quality", (float) q); r.run (0.1);
            auto x = r.run (0.1, { on (81, 1000) });
            size_t first = 0; while (first < x.size() && std::abs (x[first]) < peak (x) * 0.1f) ++first;
            const double own = ((double) first - 1000 - r.p->getLatencySamples()) * 1000 / rate;
            CHECK (own > -1 && own < 12, "%.0f Hz %s: δηλωμένη καθυστέρηση %d δείγματα, απόκλιση %.2f ms", rate, qn[q], r.p->getLatencySamples(), own);
        }
    // 4. ίδιος ήχος με διαφορετικά blocks
    {
        Rig a (48000, 512), b (48000, 37);
        auto x = a.run (0.5, { on (57, 1234), off (57, 15000) }), y = b.run (0.5, { on (57, 1234), off (57, 15000) }, true);
        float d = 0; for (size_t i = 0; i < x.size(); ++i) d = jmax (d, std::abs (x[i] - y[i]));
        CHECK (db (d) < -35, "block 512 και τυχαία blocks: διαφορά %.1f dB", db (d));
    }
    // 5. pitch bend, mod wheel, sustain
    {
        double base = 0;
        { Rig q; clean (q); auto x = q.run (1.0, { on (69, 200) }); base = pitchIn (x, q.rate, 0.3, 0.9); }
        for (auto [bend, want] : { std::pair<int, double> { 16383, 2 }, { 12288, 1 }, { 0, -2 }, { 8192, 0 } })
        {
            Rig q; clean (q); auto x = q.run (1.0, { { 0, MidiMessage::pitchWheel (1, bend) }, on (69, 200) });
            const double s = semis (pitchIn (x, q.rate, 0.3, 0.9), base);
            CHECK (std::abs (s - want) < 0.15, "pitch wheel %5d: %+.2f ημιτόνια (στόχος %+.0f)", bend, s, want);
        }
        {
            Rig q; clean (q); q.set ("bend_vco", 10); auto x = q.run (1.0, { { 0, MidiMessage::pitchWheel (1, 16383) }, on (57, 200) });
            printf ("    BEND VCO 10: %+.2f ημιτόνια\n", semis (pitchIn (x, q.rate, 0.3, 0.9), base / 2));
        }
        Rig r; clean (r);
        auto flat = r.run (1.0, { on (57) });
        r.run (0.1, { { 0, MidiMessage::controllerEvent (1, 1, 127) } });
        CHECK (std::abs (r.get ("mod_wheel") - 10) < 1e-3, "CC1 = 127 → mod wheel %.2f", r.get ("mod_wheel"));
        auto vib = r.run (1.0);
        CHECK (distance (picture_ (flat), picture_ (vib)) > 0.1, "mod wheel: ακούγεται vibrato (διαφορά %.2f)", distance (picture_ (flat), picture_ (vib)));
        r.run (0.1, { { 0, MidiMessage::controllerEvent (1, 1, 0) } });
        CHECK (r.get ("mod_wheel") < 1e-3, "CC1 = 0 → %.2f", r.get ("mod_wheel"));
        Rig s; auto x = s.run (2.6, { { 0, MidiMessage::controllerEvent (1, 64, 127) }, on (60), off (60, 9600), { 48000, MidiMessage::controllerEvent (1, 64, 0) } });
        CHECK (peak (x, 36000, 47000) > 0.02 && peak (x, 110000) < 0.002, "sustain: κρατά %.1f dB, μετά %.1f dB", db (peak (x, 36000, 47000)), db (peak (x, 110000)));
    }
    // 6. όλοι οι ήχοι, σε AUTO, ECO, HQ, και τα δύο κανάλια
    {
        const int count = Rig().p->specs[(size_t) Rig().p->find ("preset")].options.size();
        for (int q = 0; q < 3; ++q)
        {
            double lo = 100, hi = -200; bool ok = true, both = true;
            for (int n = 1; n < count; ++n)
            {
                Rig r; r.set ("quality", (float) q); r.run (0.02);
                r.set ("preset", (float) n); r.run (0.05);
                std::vector<float> right; auto x = r.run (2.0, { on (48), on (55, 12000), off (48, 72000), off (55, 72000) }, false, &right);
                both = both && x == right;
                const double p = db (peak (x)); lo = jmin (lo, p); hi = jmax (hi, p);
                ok = ok && finite (x) && finite (right) && p > -45 && p <= 0.0 && r.get ("preset") == (float) n;
                if (p <= -45 || p > 0) printf ("    preset %d %s: %.1f dB\n", n, r.p->specs[(size_t) r.p->find ("preset")].param->getCurrentValueAsText().toRawUTF8(), p);
            }
            CHECK (ok, "%d ήχοι %s: peak %.1f ως %.1f dBFS", count - 1, qn[q], lo, hi);
            CHECK (both, "%s: αριστερό = δεξί με PAN στη μέση", qn[q]);
        }
        for (float pan : { -50.0f, 50.0f })
        {
            Rig r; r.set ("pan", pan); std::vector<float> right; auto x = r.run (0.5, { on (48) }, false, &right);
            const float want = pan < 0 ? peak (x) : peak (right), other = pan < 0 ? peak (right) : peak (x);
            CHECK (want > 0.05f && other < 1e-4f, "PAN %+.0f: ένα κανάλι %.1f dB, το άλλο %.1f dB", pan, db (want), db (other));
        }
    }
    // 7. όλα τα modes: κάθε θέση κάθε διακόπτη βγάζει ήχο και διαφέρει από τις άλλες
    {
        struct M { const char* key; std::vector<std::pair<const char*, float>> context; };
        const std::vector<M> modes = {
            { "range", {} }, { "transpose", {} }, { "porta_mode", { { "portamento", 7 } } }, { "pwm_source", { { "saw_level", 0 }, { "pulse_level", 10 }, { "pulse_width", 8 }, { "attack", 6 } } },
            { "sub_mode", { { "sub_level", 10 } } }, { "vca_mode", { { "attack", 7 } } }, { "env_trigger", { { "attack", 6 }, { "vcf_env", 9 } } },
            { "lfo_wave", { { "vco_mod", 8 } } }, { "lfo_sync", { { "vco_mod", 8 }, { "lfo_rate", 9 } } }, { "lfo_div", { { "lfo_sync", 1 }, { "vco_mod", 8 } } },
            { "mods", { { "drive", 9 }, { "tri_level", 8 } } }, { "pwm_mod_source", { { "pwm_source", 0 }, { "saw_level", 0 }, { "pulse_level", 10 }, { "pulse_width", 8 } } },
            { "fm_source", { { "fm_amount", 8 } } }, { "lfo_range", { { "vco_mod", 8 } } }, { "lfo_trig", { { "vco_mod", 8 }, { "lfo_rate", 2 } } } };
        for (const auto& m : modes)
        {
            std::vector<std::vector<double>> seen; bool sounds = true; double closest = 1;
            const int count = Rig().p->specs[(size_t) Rig().p->find (m.key)].options.size();
            for (int v = 0; v < count; ++v)
            {
                Rig r; for (auto& c : m.context) r.set (c.first, c.second);
                r.set (m.key, (float) v);
                auto x = r.run (3.0, { on (48, 1000), on (60, 40000), off (60, 80000), off (48, 100000), on (55, 110000), off (55, 130000) });
                sounds = sounds && finite (x) && peak (x) > 0.02f;
                const auto pic = picture_ (x);
                for (auto& o : seen) closest = jmin (closest, distance (pic, o));
                seen.push_back (pic);
            }
            CHECK (sounds && closest > 0.01, "%-15s %d θέσεις: όλες ηχούν, μικρότερη διαφορά %.3f", m.key, count, closest);
        }
    }
    // 8. INIT μετά από ήχο
    {
        Rig r; r.set ("preset", 5); r.run (0.05);
        const float c = r.get ("vcf_freq"), a = r.get ("attack");
        r.set ("init", 1); r.run (0.05);
        CHECK (r.get ("preset") == 0 && r.get ("init") == 0 && std::abs (r.get ("vcf_freq") - 3.5f) < 0.01f, "INIT μετά από ήχο (vcf %.2f → %.2f)", c, r.get ("vcf_freq"));
        r.set ("preset", 5); r.run (0.05);
        CHECK (std::abs (r.get ("vcf_freq") - c) < 0.01f && std::abs (r.get ("attack") - a) < 0.01f, "ο ίδιος ήχος ξαναφορτώνεται");
        r.set ("preset", 0); r.run (0.05);
        CHECK (std::abs (r.get ("vcf_freq") - 3.5f) < 0.01f, "PATCH στη θέση Init");
    }
    // 9. αρπίσματα (CLOCK 1/8 στα 120 BPM = 0,25 s ανά βήμα)
    {
        auto steps = [] (int mode, int clock, bool hold, int count)
        {
            Rig r; clean (r); r.set ("arp", (float) mode); r.set ("clock", (float) clock); r.set ("hold", hold ? 1.0f : 0.0f);
            Ev ev { on (60), on (64, 10), on (67, 20) };
            if (hold) { ev.push_back (off (60, 100)); ev.push_back (off (64, 100)); ev.push_back (off (67, 100)); }
            const double len = clock == 2 ? 0.25 : 0.125;
            auto x = r.run (len * (count + 1), ev);
            std::vector<int> notes;
            for (int i = 0; i < count; ++i) { const double f = pitchIn (x, r.rate, len * i + 0.02, len * (i + 1) - 0.01); notes.push_back (f > 0 ? roundToInt (69 + semis (f, 440.0)) : 0); }
            return notes;
        };
        auto show = [] (const std::vector<int>& v) { String s; for (int n : v) s << n << " "; return s; };
        auto check = [&] (const char* what, const std::vector<int>& got, const std::vector<int>& want) { CHECK (got == want, "%s: %s", what, show (got).toRawUTF8()); };
        check ("ARP UP", steps (1, 2, false, 7), { 60, 64, 67, 60, 64, 67, 60 });
        check ("ARP U&D", steps (2, 2, false, 9), { 60, 64, 67, 64, 60, 64, 67, 64, 60 });
        check ("ARP DOWN", steps (3, 2, false, 7), { 60, 67, 64, 60, 67, 64, 60 });
        check ("ARP UP 1/16 με HOLD, χωρίς πλήκτρα", steps (1, 3, true, 7), { 60, 64, 67, 60, 64, 67, 60 });
        {
            Rig r; clean (r); r.set ("arp", 1); r.set ("lfo_rate", 6);
            auto x = r.run (3.0, { on (60), on (67, 10) });
            std::set<int> notes; for (double t = 0.02; t < 2.9; t += 0.02) { const double f = pitchIn (x, r.rate, t, t + 0.015); if (f > 0) notes.insert (roundToInt (69 + semis (f, 440.0))); }
            CHECK (notes.count (60) && notes.count (67), "ARP με ρολόι LFO: παίζουν και οι δύο νότες");
        }
        {
            Rig r; clean (r); r.set ("arp", 1); r.set ("clock", 2);
            auto x = r.run (2.0, { on (60), on (64, 10), off (64, 30000), off (60, 60000) });
            CHECK (std::abs (semis (pitchIn (x, r.rate, 0.7, 1.2), 261.63)) < 0.2 && peak (x, 70000) < 0.002, "ARP: με ένα πλήκτρο κρατά τη νότα, μετά σιωπή");
        }
    }
    // 10. sequencer
    {
        Rig r; clean (r); r.set ("clock", 2);
        auto tap = [&] (int n) { r.run (0.05, { on (n), off (n, 1000) }); };
        r.set ("load", 1); r.run (0.05);
        CHECK (r.get ("load") > 0.45f, "LOAD ανάβει");
        tap (60); tap (64);
        r.set ("rest", 1); r.run (0.05);
        tap (67);
        r.set ("legato", 1); r.run (0.05); tap (72); r.set ("legato", 0); r.run (0.05);
        CHECK (r.p->stepsShown == 5 && r.get ("rest") == 0, "5 βήματα (%d)", r.p->stepsShown.load());
        r.set ("load", 0); r.run (0.3);
        CHECK (r.get ("load") == 0 && peak (r.run (0.3)) < 0.002, "τέλος LOAD, σιωπή");
        // από την αρχή, για να ξέρουμε πού πέφτουν οι ακμές
        MemoryBlock state; r.p->getStateInformation (state);
        auto playBack = [&] (std::function<void (Rig&)> prepare, Ev ev = {})
        {
            Rig s; s.p->setStateInformation (state.getData(), (int) state.getSize()); clean (s); s.set ("clock", 2); prepare (s);
            s.run (0.01); s.set ("play", 1);
            auto x = s.run (2.75, ev);
            std::vector<int> notes;
            for (int i = 1; i <= 10; ++i) { const double f = pitchIn (x, s.rate, 0.25 * i - 0.01 + 0.04, 0.25 * i - 0.01 + 0.22); notes.push_back (f > 0 ? roundToInt (69 + semis (f, 440.0)) : 0); }
            String t; for (int n : notes) t << n << " "; printf ("    παίζει: %s\n", t.toRawUTF8());
            return std::make_pair (notes, x);
        };
        auto [notes, x] = playBack ([] (Rig&) {});
        CHECK ((notes == std::vector<int> { 60, 64, 0, 67, 72, 60, 64, 0, 67, 72 }), "PLAY: νότες, παύση, επανάληψη");
        auto gap = [&] (int step) { const int at = 12000 * step - 480; float low = 1; for (int i = at - 100; i < at + 300; i += 8) low = jmin (low, peak (x, (size_t) i, (size_t) i + 80)); return low; };
        CHECK (gap (2) < 0.3f * peak (x) && gap (5) > 0.3f * peak (x), "μικρό κενό ανάμεσα στα βήματα (%.3f), κανένα στο legato (%.3f)", gap (2), gap (5));
        CHECK ((playBack ([] (Rig& s) { s.set ("transpose", 2); }).first == notes), "ο TRANSPOSE αγνοείται στο PLAY");
        {
            auto up = playBack ([] (Rig&) {}, { on (62, 100), off (62, 2000) }).first;
            CHECK (up[0] == 62 && up[1] == 66, "πλήκτρο στο PLAY: μεταφορά (+2)");
        }
        {
            Rig s; s.p->setStateInformation (state.getData(), (int) state.getSize()); s.run (0.05);
            CHECK (s.p->stepsShown == 5, "η ακολουθία σώζεται στο project (%d βήματα)", s.p->stepsShown.load());
            s.set ("preset", 4); s.run (0.05); s.set ("init", 1); s.run (0.05);
            CHECK (s.p->stepsShown == 5, "ήχος και INIT δεν σβήνουν την ακολουθία");
            s.set ("play", 1); s.run (0.6); s.run (0.05, { { 0, MidiMessage::allNotesOff (1) } });
            CHECK (s.get ("play") == 0 && peak (s.run (1.0), 24000) < 0.002, "CC123: σταματά το PLAY");
            s.set ("load", 1); s.run (0.05); s.set ("play", 1); s.run (0.05);
            CHECK (s.get ("load") == 0, "PLAY κλείνει το LOAD");
            s.set ("load", 1); s.run (0.05);
            CHECK (s.get ("play") == 0 && s.get ("load") > 0.45f, "LOAD κλείνει το PLAY");
        }
        {
            Rig s; s.set ("play", 1); s.run (0.1);
            CHECK (s.get ("play") == 0, "άδεια ακολουθία: το PLAY σβήνει");
            s.set ("load", 1); s.run (0.05);
            for (int i = 0; i < 103; ++i) s.run (0.01, { on (40 + i % 30), off (40 + i % 30, 200) });
            CHECK (s.p->stepsShown == 100 && s.get ("load") == 0, "έως 100 βήματα (%d)", s.p->stepsShown.load());
        }
        {
            Rig s; s.set ("load", 1); s.run (0.05); s.run (0.05, { on (60), off (60, 500) }); s.set ("load", 0); s.run (0.05);
            MemoryBlock a; s.p->getStateInformation (a);
            s.set ("load", 1); s.run (0.05); s.run (0.05, { on (65), off (65, 500) });
            CHECK (s.p->stepsShown == 1, "νέο LOAD: καθαρίζει την παλιά με το πρώτο πλήκτρο");
        }
    }
    // 11. αποθήκευση και επαναφορά όλων των παραμέτρων
    {
        Rig a; a.set ("preset", 7); a.run (0.05); a.set ("vcf_freq", 1.25f); a.set ("quality", 2); a.set ("arp", 2); a.set ("tune", -3.0f); a.set ("pan", 20); a.run (0.05);
        MemoryBlock m; a.p->getStateInformation (m);
        Rig b; b.run (0.05); b.p->setStateInformation (m.getData(), (int) m.getSize()); b.run (0.05);
        int diff = 0; for (const auto& s : a.p->specs) if (std::abs (a.get (s.key) - b.get (s.key)) > 1e-3f) { ++diff; printf ("    %s %.3f / %.3f\n", s.key.toRawUTF8(), a.get (s.key), b.get (s.key)); }
        CHECK (diff == 0 && b.get ("preset") == 7, "κατάσταση: %d διαφορές σε %d παραμέτρους", diff, (int) a.p->specs.size());
        Rig c; c.p->setStateInformation (m.getData(), (int) m.getSize()); c.run (0.05);
        CHECK (std::abs (c.get ("vcf_freq") - 1.25f) < 1e-3f && c.get ("quality") == 2, "επαναφορά πριν από το πρώτο block");
        const char junk[] = "junk"; c.p->setStateInformation (junk, 4);
        CHECK (true, "άκυρη κατάσταση: καμία κατάρρευση");
    }
    // 12. όλα τα controls στα άκρα και τυχαίες τιμές ενώ παίζει
    {
        Rig r (48000, 128); Random rnd (3); r.run (0.05);
        std::vector<float> all;
        for (int round_ = 0; round_ < 150; ++round_)
        {
            for (const auto& s : r.p->specs)
                if (s.key != "preset" && s.key != "init")
                    s.param->setValueNotifyingHost (round_ == 0 ? 1.0f : round_ == 1 ? 0.0f : rnd.nextFloat());
            std::vector<float> right;
            const int n = 30 + rnd.nextInt (70);
            auto x = r.run (0.15, { on (n), on (n + 5, 100), off (n, 2000), { 6000, rnd.nextInt (5) == 0 ? MidiMessage::allNotesOff (1) : MidiMessage::noteOff (1, n + 5) } }, true, &right);
            all.insert (all.end(), right.begin(), right.end());
            all.insert (all.end(), x.begin(), x.end());
        }
        CHECK (finite (all) && peak (all) <= 1.0f, "τυχαίες τιμές: peak %.2f dBFS, χωρίς NaN", db (peak (all)));
        r.run (0.05, { { 0, MidiMessage::allNotesOff (1) } });
        r.set ("init", 1);
        CHECK (peak (r.run (2.0), 72000) < 0.002, "μετά από όλα αυτά: καμία κολλημένη νότα");
    }
    // 13. απότομη αλλαγή knob: χωρίς κλικ
    for (const char* k : { "vcf_freq", "vcf_res", "volume", "output", "pan", "saw_level", "pulse_width", "tune" })
    {
        Rig r (48000, 256); r.set ("vcf_freq", 4); r.run (0.05);
        auto& s = r.p->specs[(size_t) r.p->find (k)];
        auto base = r.run (0.5, { on (45) });
        float quiet = 0; for (size_t i = 12001; i < base.size(); ++i) quiet = jmax (quiet, std::abs (base[i] - base[i - 1]));
        s.param->setValueNotifyingHost (s.param->getValue() > 0.5f ? 0.2f : 0.8f);
        auto x = r.run (0.5);
        float jump = std::abs (x[0] - base.back()), after = 0; for (size_t i = 1; i < x.size(); ++i) { const float d = std::abs (x[i] - x[i - 1]); jump = jmax (jump, d); if (i > 12000) after = jmax (after, d); }
        CHECK (finite (x) && jump <= 1.3f * jmax (quiet, after) + 0.02f, "%-12s απότομη αλλαγή: βήμα %.3f (πριν %.3f, μετά %.3f)", k, jump, quiet, after);
    }
    // κανένα «φερμουάρ» όσο γυρίζει η ένταση ή το φίλτρο
    for (const char* k : { "volume", "vcf_freq", "output" })
    {
        Rig r (48000, 256); r.set ("saw_level", 0); r.set ("sub_level", 0); r.set ("vcf_res", 10); r.set ("vcf_env", 0); r.set ("vcf_kybd", 0); r.set ("vca_mode", 1);
        auto& s = r.p->specs[(size_t) r.p->find (k)];
        s.param->setValueNotifyingHost (0.3f); r.run (0.6, { on (48) });
        auto x = r.run (1.0, {}, false, nullptr, [&] (int a) { s.param->setValueNotifyingHost (0.3f + 0.4f * (float) a / 48000.0f); });
        double worst = -200;
        for (size_t at = 0; at + 4096 <= x.size(); at += 2048)
        {
            std::vector<float> part (x.begin() + (long) at, x.begin() + (long) at + 4096);
            const auto m = spectrum (part, 0, 12); double all = 1e-20, high = 1e-20;
            for (size_t i = 3; i < m.size(); ++i) { all += m[i]; if (i * 48000.0 / 4096 > 6000) high += m[i]; }
            if (all > 1e-3) worst = jmax (worst, 10 * std::log10 (high / all));
        }
        CHECK (worst < -55, "%-10s γύρισμα χωρίς σκαλοπάτια: θόρυβος %.1f dB", k, worst);
    }
    // 14. νεκρή ζώνη: κάθε δέκατο κάθε knob αλλάζει τον ήχο
    {
        std::map<String, std::vector<std::pair<const char*, float>>> context = {
            { "pulse_width", { { "saw_level", 0 }, { "pulse_level", 10 }, { "sub_level", 0 } } },
            { "vcf_env", { { "vcf_freq", 1.5f } } }, { "vcf_mod", { { "vcf_freq", 4 }, { "vcf_res", 6 } } }, { "vcf_kybd", { { "vcf_freq", 2 } } },
            { "attack", { { "sustain", 10 } } }, { "decay", { { "sustain", 0 }, { "vca_mode", 0 } } }, { "release", { { "sustain", 10 } } },
            { "lfo_rate", { { "vco_mod", 8 } } }, { "portamento", { { "porta_mode", 0 } } },
            { "bend_vco", { { "pitch", 1 } } }, { "bend_vcf", { { "pitch", -1 }, { "vcf_freq", 5 }, { "vcf_res", 6 } } }, { "bend_lfo", { { "mod_wheel", 10 } } }, { "mod_wheel", { { "bend_lfo", 8 } } },
            { "pitch", {} }, { "fm_amount", { { "fm_source", 1 }, { "vcf_freq", 4 }, { "vcf_res", 5 } } }, { "drive", {} }, { "tri_level", { { "saw_level", 0 }, { "sub_level", 0 } } },
            { "velocity", {} }, { "pan", {} }, { "vcf_freq", {} }, { "vcf_res", { { "vcf_freq", 5 } } } };
        const auto all = Rig().p->specs.size();
        for (size_t i = 0; i < all; ++i)
        {
            const auto key = Rig().p->specs[i].key;
            if (! Rig().p->specs[i].options.isEmpty() || key == "load") continue;
            std::vector<double> prevPic; std::vector<float> prevRight; int dead = 0; String where; double smallest = 1;
            for (int t = 0; t <= 10; ++t)
            {
                Rig r; for (auto& c : context[key]) r.set (c.first, c.second);
                r.p->specs[i].param->setValueNotifyingHost ((float) t / 10.0f);
                std::vector<float> right;
                auto x = r.run (3.0, { on (48, 100), off (48, 48000), on (72, 60000), off (72, 96000) }, false, &right);
                auto pic = picture_ (x); const auto other = picture_ (right); pic.insert (pic.end(), other.begin(), other.end());
                if (t > 0) { const double d = distance (pic, prevPic); smallest = jmin (smallest, d); if (d < 0.004) { ++dead; where << (t - 1) * 10 << "-" << t * 10 << "% "; } }
                prevPic = std::move (pic);
            }
            CHECK (dead == 0, "νεκρή ζώνη %-12s: %d/10 (%s) μικρότερη αλλαγή %.4f", key.toRawUTF8(), dead, where.toRawUTF8(), smallest);
        }
    }
    // 15. aliasing
    for (int q = 0; q < 3; ++q)
        for (int wave = 0; wave < 2; ++wave)
            for (double rate : { 44100.0, 48000.0, 96000.0 })
                for (int note : { 72, 84, 96 })
                {
                    Rig r (rate, 512); clean (r); r.set ("quality", (float) q);
                    if (wave) { r.set ("saw_level", 0); r.set ("pulse_level", 10); }
                    r.run (0.05);
                    auto x = r.run (2.5, { on (note) });
                    const auto a = alias (x, rate, pitchOf (x, rate, (size_t) rate));
                    CHECK (a.first < -35, "aliasing %-4s %s %5.0f Hz νότα %d: συνολικό %.1f dB, χειρότερη κορυφή %.1f dB", qn[q], wave ? "pulse" : "saw  ", rate, note, a.first, a.second);
                }
    // 16. επεξεργαστική ισχύς
    for (int q = 0; q < 3; ++q)
    {
        Rig r (48000, 128); r.set ("quality", (float) q); r.run (0.05);
        double t0 = Time::getMillisecondCounterHiRes();
        r.run (4.0, { on (48) });
        const double still = (Time::getMillisecondCounterHiRes() - t0) / 40.0;
        t0 = Time::getMillisecondCounterHiRes();
        r.run (4.0, {}, false, nullptr, [&] (int a) { r.set ("vcf_freq", 3.0f + 4.0f * (float) (a % 48000) / 48000.0f); });
        printf ("    CPU %s: %.0f%% ενός πυρήνα εδώ, %.0f%% με κίνηση knob\n", qn[q], still, (Time::getMillisecondCounterHiRes() - t0) / 40.0);
    }
    // 17. δείγμα ήχου και εικόνα του παραθύρου
    {
        Rig r (48000, 256); std::vector<float> l, rr;
        auto add = [&] (Ev ev, double sec) { std::vector<float> right; auto x = r.run (sec, ev, false, &right); l.insert (l.end(), x.begin(), x.end()); rr.insert (rr.end(), right.begin(), right.end()); };
        Ev line; int at = 0; for (int n : { 36, 48, 43, 46 }) { line.push_back (on (n, at)); line.push_back (off (n, at + 20000)); at += 24000; }
        add (line, 2.4);
        for (int n : { 1, 8, 27, 45 }) { r.set ("preset", (float) n); add (line, 2.6); }
        r.set ("preset", 0); r.set ("arp", 2); r.set ("clock", 3);
        add ({ on (48), on (51, 10), on (55, 20), on (60, 30), off (48, 180000), off (51, 180000), off (55, 180000), off (60, 180000) }, 4.5);
        wav (outDir.getChildFile (String::fromUTF8 ("SOHO-101 δείγμα.wav")), l, rr, 48000);

        Rig s; s.run (0.05); s.run (0.3, { on (45) });
        std::unique_ptr<AudioProcessorEditor> e (s.p->createEditor());
        e->setSize (1760, 970);
        auto img = e->createComponentSnapshot (e->getLocalBounds());
        FileOutputStream f (outDir.getChildFile (String::fromUTF8 ("Παράθυρο plugin.png")));
        f.setPosition (0); f.truncate(); PNGImageFormat().writeImageToStream (img, f);
    }
    printf ("\nΑΠΟΤΥΧΙΕΣ: %d\n", failures);
    return failures > 0;
}
