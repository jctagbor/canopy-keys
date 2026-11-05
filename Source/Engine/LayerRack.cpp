// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "LayerRack.h"
#include "SampleStore.h"
#include <cmath>
#include <cstring>

namespace canopy
{
LayerRack::LayerRack()
{
    for (int i = 0; i < kMaxLayers; ++i)
    {
        current[(size_t) i].store (nullptr);
        pending[(size_t) i].store (nullptr);
        pendingFlag[(size_t) i].store (false);
        retired[(size_t) i].store (nullptr);
        presetRequest[(size_t) i].store (-1);
        played[(size_t) i].fill (-1);
        sustainDown[(size_t) i] = false;
    }
}

LayerRack::~LayerRack()
{
    for (int i = 0; i < kMaxLayers; ++i)
    {
        delete current[(size_t) i].exchange (nullptr);
        delete pending[(size_t) i].exchange (nullptr);
        delete retired[(size_t) i].exchange (nullptr);
    }
    delete[] scratch;
}

// ------------------------------------------------------------ message thread
bool LayerRack::post (int index, SoundFont* font)
{
    if (index < 0 || index >= kMaxLayers) return false;
    if (swapInFlight (index)) return false;
    pending[(size_t) index].store (font, std::memory_order_release);
    pendingFlag[(size_t) index].store (true, std::memory_order_release);
    return true;
}

bool LayerRack::swapInFlight (int index) const
{
    return pendingFlag[(size_t) index].load (std::memory_order_acquire)
        || retired[(size_t) index].load (std::memory_order_acquire) != nullptr;
}

SoundFont* LayerRack::collectRetired (int index)
{
    return retired[(size_t) index].exchange (nullptr, std::memory_order_acq_rel);
}

void LayerRack::requestPreset (int index, int presetIndex)
{
    if (index >= 0 && index < kMaxLayers) presetRequest[(size_t) index].store (presetIndex, std::memory_order_release);
}

int LayerRack::currentPresetOf (int index) const
{
    auto* sf = peek (index);
    return sf != nullptr ? sf->currentPreset() : -1;
}

// ---------------------------------------------------------------- audio thread
void LayerRack::prepare (double sr, int maxBlockSize, int voicesPerLayer)
{
    sampleRate = sr;
    maxVoices = voicesPerLayer;
    if (maxBlockSize > maxBlock || scratch == nullptr)
    {
        delete[] scratch;
        maxBlock = maxBlockSize < 64 ? 64 : maxBlockSize;
        scratch = new float[(size_t) maxBlock * 2];
    }
    pool.prepare (maxBlock);
    for (int i = 0; i < kMaxLayers; ++i)
    {
        if (auto* sf = current[(size_t) i].load())
        {
            sf->allSoundOff();
            sf->setSampleRate (sr);
            sf->setMaxVoices (maxVoices);
        }
        played[(size_t) i].fill (-1);
    }
}

void LayerRack::installPending()
{
    for (int i = 0; i < kMaxLayers; ++i)
    {
        auto& flag = pendingFlag[(size_t) i];
        if (! flag.load (std::memory_order_acquire)) continue;
        if (retired[(size_t) i].load (std::memory_order_acquire) != nullptr) continue; // previous one not collected yet

        SoundFont* incoming = pending[(size_t) i].exchange (nullptr, std::memory_order_acq_rel);
        SoundFont* old = current[(size_t) i].exchange (incoming, std::memory_order_acq_rel);
        flag.store (false, std::memory_order_release);
        played[(size_t) i].fill (-1);
        sustainDown[(size_t) i] = false;
        lastMisses[(size_t) i] = 0;
        if (incoming != nullptr)
        {
            // The font was prepared on the loader thread with whatever rate the processor knew then;
            // the device may have started (or changed rate) since. Pin it to the live rate now.
            incoming->setSampleRate (sampleRate);
            incoming->setMaxVoices (maxVoices);
            // Force a full settings refresh on the new font.
            applied[(size_t) i].level = -1.0f;
            applied[(size_t) i].pan = -99.0f;
            applied[(size_t) i].tuneCents = -9999.0f;
            applied[(size_t) i].transpose = -999;
            applySettings (i, *incoming);
            incoming->setPitchBendRange (rack.bendRange);
        }
        if (old != nullptr)
        {
            old->allSoundOff();
            retired[(size_t) i].store (old, std::memory_order_release);
        }
    }
    for (int i = 0; i < kMaxLayers; ++i)
    {
        const int req = presetRequest[(size_t) i].exchange (-1, std::memory_order_acq_rel);
        if (req >= 0)
            if (auto* sf = current[(size_t) i].load (std::memory_order_acquire))
            {
                sf->selectPreset (req);
                played[(size_t) i].fill (-1);
            }
    }
}

void LayerRack::applySettings (int index, SoundFont& sf)
{
    auto& s = settings[(size_t) index];
    auto& a = applied[(size_t) index];
    if (a.level != s.level)         { sf.setVolume (s.level); a.level = s.level; }
    if (a.pan != s.pan)             { sf.setPan (s.pan); a.pan = s.pan; }
    const float cents = s.tuneCents + rack.masterTuneCents;
    if (a.tuneCents != cents)       { sf.setTuning (cents / 100.0f); a.tuneCents = cents; }
}

bool LayerRack::layerListens (int index, int channel) const
{
    const auto& s = settings[(size_t) index];
    return s.midiChannel == 0 || s.midiChannel == channel;
}

static inline float shapeVelocity (int vel, float curve)
{
    float v = (float) vel / 127.0f;
    const float gamma = curve >= 0.0f ? 1.0f / (1.0f + 2.0f * curve) : (1.0f - 2.0f * curve);
    v = std::pow (v, gamma);
    return v < 0.02f ? 0.02f : (v > 1.0f ? 1.0f : v);
}

void LayerRack::handleEvent (const MidiEvent& e)
{
    bool anySolo = false;
    for (int i = 0; i < kMaxLayers; ++i)
        if (settings[(size_t) i].solo && current[(size_t) i].load (std::memory_order_relaxed) != nullptr) { anySolo = true; break; }

    const int note = e.data1;
    const bool inPadZone = rack.padSilent && isInPadZone (note);

    for (int i = 0; i < kMaxLayers; ++i)
    {
        auto* sf = current[(size_t) i].load (std::memory_order_acquire);
        if (sf == nullptr) continue;
        const auto& s = settings[(size_t) i];
        if (! layerListens (i, e.channel())) continue;
        auto& keys = played[(size_t) i];

        if (e.isNoteOff())
        {
            const int sent = keys[(size_t) note];
            if (sent >= 0) { sf->noteOff (sent); keys[(size_t) note] = -1; }
        }
        else if (e.isNoteOn())
        {
            if (inPadZone) continue;
            if (s.mute || (anySolo && ! s.solo)) continue;
            if (note < s.lowKey || note > s.highKey) continue;
            if (e.data2 < s.lowVel || e.data2 > s.highVel) continue;
            const int key = note + s.transpose;
            if (key < 0 || key > 127) continue;
            const int already = keys[(size_t) note];
            if (already >= 0) sf->noteOff (already);
            sf->noteOn (key, shapeVelocity (e.data2, s.velCurve));
            keys[(size_t) note] = (int16_t) key;
        }
        else if (e.isCC())
        {
            const int cc = e.data1, value = e.data2;
            switch (cc)
            {
                case 64:                       // sustain
                    if (s.sustain) { sf->setSustain (value >= 64); sustainDown[(size_t) i] = value >= 64; }
                    break;
                case 7: case 10: case 121:     // volume / pan / reset - the layer owns these
                    break;
                case 120: case 123:            // all sound off / all notes off
                    if (cc == 120) sf->allSoundOff(); else sf->allNotesOff();
                    keys.fill (-1);
                    break;
                default:
                    sf->controlChange (cc, value);
                    break;
            }
        }
        else if (e.isPitchBend())
        {
            if (s.pitchBend) sf->setPitchWheel (e.data1 | (e.data2 << 7));
        }
    }
}

void LayerRack::render (float* left, float* right, int numFrames, const MidiEvent* events, int numEvents)
{
    std::memset (left, 0, sizeof (float) * (size_t) numFrames);
    std::memset (right, 0, sizeof (float) * (size_t) numFrames);
    if (scratch == nullptr || numFrames <= 0) return;
    if (numFrames > maxBlock) numFrames = maxBlock;

    // Push the latest settings to each font (cheap when nothing changed), and queue the disk
    // pages each playing voice will need next.
    for (int i = 0; i < kMaxLayers; ++i)
        if (auto* sf = current[(size_t) i].load (std::memory_order_acquire))
        {
            applySettings (i, *sf);
            sf->prefetch();
            const unsigned m = sf->missCount();
            if (m != lastMisses[(size_t) i]) { SampleStore::addMisses (m - lastMisses[(size_t) i]); lastMisses[(size_t) i] = m; }
        }

    // Sample-accurate: render the slice before each event, then apply the event.
    int pos = 0, ev = 0;
    bool firstSlice = true;
    while (pos < numFrames)
    {
        int next = numFrames;
        while (ev < numEvents && events[ev].frame <= pos) handleEvent (events[ev++]);
        if (ev < numEvents && events[ev].frame < next) next = events[ev].frame;
        const int len = next - pos;
        if (len > 0)
        {
            SoundFont* fonts[kMaxLayers];
            int numFonts = 0;
            for (int i = 0; i < kMaxLayers; ++i)
            {
                auto* sf = current[(size_t) i].load (std::memory_order_acquire);
                if (sf != nullptr && sf->isLoaded()) fonts[numFonts++] = sf;
            }
            const bool mixed = numFonts > 0;
            if (mixed)
            {
                pool.render (fonts, numFonts, scratch, len);
                const float g = rack.master;
                for (int n = 0; n < len; ++n)
                {
                    left[pos + n]  = scratch[2 * n] * g;
                    right[pos + n] = scratch[2 * n + 1] * g;
                }
            }
            pos = next;
        }
        firstSlice = false;
    }
    (void) firstSlice;
    while (ev < numEvents) handleEvent (events[ev++]);
}

void LayerRack::panic()
{
    for (int i = 0; i < kMaxLayers; ++i)
    {
        if (auto* sf = current[(size_t) i].load (std::memory_order_acquire)) { sf->setSustain (false); sf->killAllVoices(); }
        played[(size_t) i].fill (-1);
        sustainDown[(size_t) i] = false;
    }
}

void LayerRack::allNotesOff()
{
    for (int i = 0; i < kMaxLayers; ++i)
    {
        if (auto* sf = current[(size_t) i].load (std::memory_order_acquire)) sf->allNotesOff();
        played[(size_t) i].fill (-1);
    }
}

int LayerRack::activeVoices() const
{
    int n = 0;
    for (int i = 0; i < kMaxLayers; ++i)
        if (auto* sf = current[(size_t) i].load (std::memory_order_acquire)) n += sf->activeVoices();
    return n;
}
} // namespace canopy
