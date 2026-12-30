// Φορτώνει το χτισμένο .vst3 όπως ένας host και ζωγραφίζει τις σελίδες του S88 με τον κώδικα του Flow.
//   ./soho101_vst3_test <SOHO-101.vst3> <φάκελος εξόδου>
#include <juce_audio_processors/juce_audio_processors.h>
#include "S88Art.h"
#include <cstdio>
using namespace juce;

static int failures = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (! ok_) ++failures; printf ("%s ", ok_ ? "PASS" : "FAIL"); printf (__VA_ARGS__); printf ("\n"); } while (0)

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui;
    const File plugin (argv[1]), outDir (String::fromUTF8 (argv[2]));
    VST3PluginFormat format;
    OwnedArray<PluginDescription> found;
    format.findAllTypesForFile (found, plugin.getFullPathName());
    CHECK (found.size() == 1 && found[0]->name == "SOHO-101" && found[0]->isInstrument, "σάρωση: %d plugin", found.size());
    if (found.isEmpty()) return 1;
    String error;
    auto p = format.createInstanceFromDescription (*found[0], 48000, 256, error);
    CHECK (p != nullptr, "φόρτωση %s", error.toRawUTF8());
    if (p == nullptr) return 1;
    p->setRateAndBufferSizeDetails (48000, 256);
    p->prepareToPlay (48000, 256);
    const auto& params = p->getParameters();
    auto pump = [] { MessageManager::getInstance()->runDispatchLoopUntil (20); };
    auto run = [&] (double sec, MidiBuffer first = {})
    {
        std::vector<float> out;
        for (int at = 0; at < (int) (sec * 48000); at += 256)
        {
            AudioBuffer<float> a (jmax (2, p->getTotalNumOutputChannels()), 256); a.clear();
            MidiBuffer m; if (at == 0) m = first;
            p->processBlock (a, m);
            for (int i = 0; i < 256; ++i) out.push_back (a.getSample (0, i));
            if (at % 4096 == 0) pump();
        }
        return out;
    };
    auto note = [] (int n, std::initializer_list<MidiMessage> before = {}) { MidiBuffer m; for (auto& x : before) m.addEvent (x, 0); m.addEvent (MidiMessage::noteOn (1, n, (uint8) 100), 1); return m; };
    auto hz = [] (const std::vector<float>& x)
    {
        double first = -1, last = 0; int n = 0; bool armed = false;
        float h = 0; for (size_t i = 12000; i < x.size(); ++i) h = jmax (h, std::abs (x[i]));
        for (size_t i = 12001; i < x.size(); ++i)
        {
            if (x[i] < -0.3f * h) armed = true;
            if (armed && x[i - 1] <= 0 && x[i] > 0) { const double t = (double) i - 1 + x[i - 1] / (x[i - 1] - x[i]); if (first < 0) first = t; else ++n; last = t; armed = false; }
        }
        return n > 0 ? 48000.0 * n / (last - first) : 0.0;
    };
    MidiBuffer stop; stop.addEvent (MidiMessage::allNotesOff (1), 0);

    flow::S88Art art;
    CHECK (art.load (flow::S88Art::bundleFolder (plugin)), "s88.json μέσα στο .vst3");
    CHECK (art.resolve (params).isEmpty() && art.pages.size() == 7, "%d σελίδες, όλα τα controls βρέθηκαν", (int) art.pages.size());
    auto find = [&] (const String& key) -> AudioProcessorParameter*
    {
        for (const auto& pg : art.pages) { const int i = pg.params.indexOf (key); if (i >= 0) return params[pg.idx[(size_t) i]]; }
        jassertfalse;
        return nullptr;
    };
    for (int i = 0; i < art.pages.size(); ++i)
    {
        String names; bool ok = art.pages[i].params.size() == 8;
        for (const auto idx : art.pages[i].idx) names << (idx >= 0 ? params[idx]->getName (32) : String ("?")) << " | ";
        CHECK (ok, "σελίδα %d: %s", i + 1, names.toRawUTF8());
    }
    run (0.1);
    auto x = run (1.0, note (69));
    CHECK (find ("VOLUME") != nullptr && std::abs (x.back()) < 1.0f, "νότα μέσω host");
    auto loud = [] (const std::vector<float>& v) { float m = 0; for (size_t i = v.size() / 2; i < v.size(); ++i) m = jmax (m, std::abs (v[i])); return m; };
    CHECK (loud (x) > 0.02f, "ηχεί: %.3f", loud (x));
    run (0.2, [&] { MidiBuffer m; m.addEvent (MidiMessage::pitchWheel (1, 16383), 0); m.addEvent (MidiMessage::controllerEvent (1, 1, 127), 0); return m; }());
    CHECK (find ("PITCH")->getValue() > 0.99f && find ("MOD WHEEL")->getValue() > 0.99f, "οι ρόδες φαίνονται στις σελίδες");
    run (0.5, [&] { MidiBuffer m = stop; m.addEvent (MidiMessage::controllerEvent (1, 1, 0), 0); m.addEvent (MidiMessage::pitchWheel (1, 8192), 0); return m; }());

    // PATCH από τον host, όπως το γυρίζει το S88
    auto* preset = find ("PATCH");
    preset->setValueNotifyingHost (6.0f / 55.0f); run (0.3);
    const float cut = find ("VCF FREQ") != nullptr ? find ("VCF FREQ")->getValue() : -1;
    MemoryBlock state; p->getStateInformation (state);
    // LOAD και βήματα, όπως από τη σελίδα του S88
    auto* load = find ("LOAD");
    load->setValueNotifyingHost (1.0f); run (0.2);
    run (0.1, note (60)); run (0.1, stop);
    find ("REST")->setValueNotifyingHost (1.0f); run (0.2);
    CHECK (load->getCurrentValueAsText().startsWith ("Step 02") && find ("REST")->getValue() < 0.5f, "LOAD από την οθόνη: %s", load->getCurrentValueAsText().toRawUTF8());
    load->setValueNotifyingHost (load->getValue() - 0.1f); run (0.2);
    CHECK (load->getCurrentValueAsText() == "Off", "στροφή αριστερά: LOAD %s", load->getCurrentValueAsText().toRawUTF8());
    load->setValueNotifyingHost (0.1f); run (0.2);
    CHECK (load->getCurrentValueAsText() != "Off", "στροφή δεξιά από το 0: LOAD %s", load->getCurrentValueAsText().toRawUTF8());
    load->setValueNotifyingHost (0.0f); run (0.2);
    p->setStateInformation (state.getData(), (int) state.getSize()); run (0.3);
    CHECK (std::abs (find ("VCF FREQ")->getValue() - cut) < 0.01f, "επαναφορά project");

    // οι οθόνες του S88: δύο 480 x 272 ανά σελίδα
    auto sheet = [&] (const String& file, int from, int count)
    {
        Image img (Image::RGB, 960, count * 280, true);
        Graphics g (img);
        for (int i = 0; i < count; ++i)
            for (int s = 0; s < 2; ++s)
            {
                Graphics::ScopedSaveState keep (g);
                g.setOrigin (s * 480, i * 280);
                g.reduceClipRegion (0, 0, 480, 272);
                art.draw (g, s, from + i, params, Font (FontOptions (16.0f, Font::bold)));
            }
        FileOutputStream f (outDir.getChildFile (file)); f.setPosition (0); f.truncate(); PNGImageFormat().writeImageToStream (img, f);
    };
    preset->setValueNotifyingHost (0.0f); run (0.3);
    sheet (String::fromUTF8 ("S88 σελίδες 1-4.png"), 0, 4);
    sheet (String::fromUTF8 ("S88 σελίδες 5-7.png"), 4, 3);

    // άνοιγμα και κλείσιμο παραθύρου, πολλά στιγμιότυπα
    for (int i = 0; i < 5; ++i) { std::unique_ptr<AudioProcessorEditor> e (p->createEditor()); pump(); }
    CHECK (true, "παράθυρο: άνοιγμα και κλείσιμο 5 φορές");
    {
        std::vector<std::unique_ptr<AudioPluginInstance>> many;
        for (int i = 0; i < 4; ++i) many.push_back (format.createInstanceFromDescription (*found[0], 44100, 512, error));
        CHECK (many.back() != nullptr, "4 στιγμιότυπα μαζί");
    }
    CHECK (true, "και κλείσιμο αμέσως");
    p.reset();
    printf ("\nΑΠΟΤΥΧΙΕΣ: %d\n", failures);
    return failures > 0;
}
