#pragma once
// Arpeggio και sequencer του SH-101, πάνω από τα «πλήκτρα» της μηχανής (VoiceKeys).
// Η συμπεριφορά ακολουθεί το machines/sh101/docs/sequencer.md του Lemus (AGPL-3.0). Όλα στο audio thread.
#include "lemus/voice_keys.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

struct Player
{
    static constexpr int maxSteps = 100;
    enum { arpOff, arpUp, arpUpDown, arpDown };
    struct Step { int note = 60; bool legato = false, rest = false; };

    std::array<Step, maxSteps> steps {};
    int count = 0, version = 0;              // version: αλλάζει με κάθε νέο βήμα
    int arp = arpOff;
    bool load = false, play = false, hold = false, pedal = false, legato = false;
    int transposePanel = 1;                  // διακόπτης TRANSPOSE: 0 L, 1 M, 2 H
    int keyTranspose = 0;                    // πλήκτρο όσο παίζει ο sequencer, από το C4
    bool clockReset = false;                 // η μηχανή ξαναρχίζει το LFO και το σβήνει

    Player() { held.reserve (128); latched.reserve (128); }
    void prepare (double rate) { gapSamples = std::max (1, (int) (0.002 * rate)); }

    void setArp (sh101::VoiceKeys& k, int mode) { if (mode != arp) { arp = mode; direction = 1; settle (k); } }
    void setHold (sh101::VoiceKeys& k, bool h)
    {
        if (h == hold) return;
        hold = h;
        k.setPedal (hold);
        if (hold) latched = held; else latched.clear();
        settle (k);
    }
    void setPlay (sh101::VoiceKeys& k, bool on)
    {
        if (on == play) return;
        release (k);
        pending = -1;
        play = on;
        if (play)
        {
            load = false;
            if (count == 0) { play = false; settle (k); return; }
            position = -1;
            clockReset = true;
        }
        else settle (k);
    }
    void setLoad (sh101::VoiceKeys& k, bool on)
    {
        if (on == load) return;
        if (on)
        {
            // από το PLAY: διόρθωση από το επόμενο βήμα. Από κανονικό παίξιμο: νέα ακολουθία με το πρώτο πλήκτρο
            fresh = ! (play && position >= 0);
            write = fresh ? 0 : (position + 1) % maxSteps;
            setPlay (k, false);
            release (k);
            keyTranspose = 0;
        }
        load = on;
        settle (k);
    }
    void addRest() { if (load) add ({ 60, false, true }); }

    void noteOn (sh101::VoiceKeys& k, int n, sh101::Trigger trigger)
    {
        const bool first = held.empty();
        remove (held, n);
        held.push_back (n);
        if (load)
        {
            if (write >= maxSteps) load = false;      // γεμάτη: το πλήκτρο παίζει κανονικά
            else add ({ n + 12 * (transposePanel - 1), legato, false });
            pass (k, n, trigger);
            return;
        }
        if (play) { keyTranspose = n - 60; return; }
        if (arp != arpOff)
        {
            if (hold) { if (first) latched.clear(); remove (latched, n); latched.push_back (n); }
            if (first) clockReset = true;
            if (running()) return;                    // οι νότες αλλάζουν με το ρολόι
            if (hold) { move (k, n, trigger); return; }
        }
        pass (k, n, trigger);
    }
    void noteOff (sh101::VoiceKeys& k, int n)
    {
        remove (held, n);
        if (play) return;
        if (arp != arpOff && ! load) { settle (k); return; }
        k.noteOff (n);
        if (current == n) current = held.empty() ? -1 : held.back();
    }
    void allOff (sh101::VoiceKeys& k)
    {
        held.clear(); latched.clear();
        current = pending = -1;
        play = hold = false;
        keyTranspose = 0;
        k.allNotesOff();
    }

    // μία φορά ανά δείγμα. edge: ακμή του ρολογιού (LFO ή υποδιαίρεση του host)
    void tick (sh101::VoiceKeys& k, bool edge, sh101::Trigger trigger)
    {
        if (pending >= 0 && --gap <= 0) { k.noteOn (pending, trigger); current = pending; pending = -1; }
        if (! edge) return;
        if (play)
        {
            position = (position + 1) % count;
            const auto& s = steps[(size_t) position];
            const int n = s.note + keyTranspose;
            if (s.rest) { release (k); pending = -1; }
            else if (s.legato && current >= 0) move (k, n, trigger);
            else { release (k); pending = n; gap = gapSamples; }      // όπως το firmware: μικρό κενό στην πύλη
        }
        else if (! load && running())
        {
            const int n = next();
            if (n >= 0) move (k, n, trigger);
        }
    }
    bool running() const { return arp != arpOff && ! play && ! load && (hold ? latched.size() >= 2 : held.size() >= 2); }
    int stepPosition() const { return load ? write : play ? position + 1 : count; }

private:
    std::vector<int> held, latched;
    int current = -1, pending = -1, gap = 0, gapSamples = 96, position = -1, write = 0, direction = 1;
    bool fresh = true;

    static void remove (std::vector<int>& v, int n) { v.erase (std::remove (v.begin(), v.end(), n), v.end()); }
    void add (Step s)
    {
        if (write >= maxSteps) return;
        if (fresh) { count = 0; fresh = false; }
        steps[(size_t) write++] = s;
        count = std::max (count, write);
        ++version;
    }
    void pass (sh101::VoiceKeys& k, int n, sh101::Trigger trigger) { k.noteOn (n, trigger); current = n; }
    void release (sh101::VoiceKeys& k)
    {
        // όλα όσα έχουμε πατήσει στη μηχανή
        const bool h = hold;
        k.allNotesOff();
        k.setPedal (h);
        current = -1;
    }
    void move (sh101::VoiceKeys& k, int n, sh101::Trigger trigger)
    {
        if (n == current) return;
        const int old = current;
        k.noteOn (n, trigger);                        // πρώτα η νέα: η πύλη μένει ανοιχτή
        if (old >= 0) k.noteOff (old);
        current = n;
    }
    // Ποιες νότες πρέπει να είναι κάτω τώρα, μετά από αλλαγή πλήκτρων ή διακόπτη.
    void settle (sh101::VoiceKeys& k)
    {
        if (play || running()) return;
        if (load) { return; }
        const auto& keys = hold && arp != arpOff ? latched : held;
        if (keys.empty())
        {
            if (current >= 0) { k.noteOff (current); current = -1; }
            return;
        }
        if (arp != arpOff && hold) { move (k, keys.back(), sh101::Trigger::GateTrig); return; }
        for (int n : keys) if (n != current) k.noteOn (n, sh101::Trigger::Gate);
        if (current >= 0 && std::find (keys.begin(), keys.end(), current) == keys.end()) k.noteOff (current);
        current = keys.back();
    }
    int next()
    {
        const auto& keys = hold ? latched : held;
        int above = 1000, below = -1000, low = 1000, high = -1000;
        for (int n : keys)
        {
            low = std::min (low, n); high = std::max (high, n);
            if (n > current) above = std::min (above, n);
            if (n < current) below = std::max (below, n);
        }
        if (low > high) return -1;
        if (arp == arpUp) return above < 1000 ? above : low;
        if (arp == arpDown) return below > -1000 ? below : high;
        if (direction > 0 && above == 1000) direction = -1;
        else if (direction < 0 && below == -1000) direction = 1;
        const int n = direction > 0 ? above : below;
        return n < 1000 && n > -1000 ? n : low;
    }
};
