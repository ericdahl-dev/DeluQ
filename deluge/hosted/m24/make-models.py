#!/usr/bin/env python3
"""Makes models/, the sound models of M24, from their source (PIN.md): takes the files the 21 models need, changes them
from the original's sample rate to 44100 Hz, leaves out what M24 doesn't ship, and gives everything names of its own.

  make-models.py SOURCE           writes models/ beside this script
  make-models.py SOURCE --check   writes nothing: fails if models/ is not what it would write

SOURCE is a checkout of the eurorack repository at the commit in PIN.md, with its submodule stmlib. Nothing of it is run.
Every replacement must match exactly once (or the stated number of times), so a later pin that has changed one of these
places stops here and has to be looked at.

The rate. The original runs at 47872.34 Hz (it says 48000 in places, and is 0.27 % slow there). R is how many of its
samples pass for one of ours. A one-pole step c taken once a sample, or once a 12-sample block, becomes 1 - (1 - c)^R; a
small rate of decay is multiplied by R; a frequency written as a fraction of the sample rate is multiplied by R when it is
a constant, and one computed from the note is multiplied by 1 / R (kRateRatio) where the code compares it with constants
that shape the sound. How near the result is to the original was measured, model by model (PIN.md).
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
R = 47872.34 / 44100


def p(c): return '%.7gf' % (1 - (1 - c) ** R)      # one-pole step
def x(c): return '%.7gf' % (c * R)                 # small decay rate, or frequency
def n(c): return '%.7gf' % (c / R)                 # length in samples
WHITE = '%.7gf' % R ** -.5   # white noise: the same power per hertz


E, E2, D, FX, PM = ('plaits/dsp/' + d for d in ('engine/', 'engine2/', 'drums/', 'fx/', 'physical_modelling/'))
EDITS = [
    # The rates. kSampleRate keeps its 0.27 % distance from the true rate, so
    # that drum lengths come out as on the original hardware.
    ('plaits/dsp/dsp.h', [
        ('kSampleRate = 48000.0f;', 'kSampleRate = 48000.0f * (44100.0f / 47872.34f);'),
        ('kCorrectedSampleRate = 47872.34f;',
         'kCorrectedSampleRate = 44100.0f;\nstatic const float kRateRatio = 44100.0f / 47872.34f;')]),
    # Low-pass gate: rise per block, and its cutoff as a fraction of the rate.
    ('plaits/dsp/envelope.h', [
        ('? 0.6f', '? ' + p(.6)),
        ('0.003f + 0.3f * vactrol_state_4 + hf * 0.04f',
         '%s + %s * vactrol_state_4 + hf * %s' % (x(.003), x(.3), x(.04)))]),
    ('stmlib/dsp/limiter.h', [('0.05f, 0.00002f', '%s, %s' % (p(.05), p(.00002)))]),
    # Knob smoothing, once a block.
    (E + 'chord_engine.cc', [
        ('morph, 0.1f)', 'morph, %s)' % p(.1)), ('timbre, 0.1f)', 'timbre, %s)' % p(.1)),
        ('note_f0 * 32.0f', 'note_f0 * kRateRatio * 32.0f')]),
    (E2 + 'string_machine_engine.cc', [
        ('morph, 0.1f)', 'morph, %s)' % p(.1)), ('timbre, 0.1f)', 'timbre, %s)' % p(.1)),
        ('note_f0 * 32.0f', 'note_f0 * kRateRatio * 32.0f')]),
    (E + 'wavetable_engine.cc', [
        ('timbre * 6.9999f, 0.2f', 'timbre * 6.9999f, ' + p(.2)),
        ('morph * 6.9999f, 0.2f', 'morph * 6.9999f, ' + p(.2)),
        ('harmonics * 6.9999f, 0.05f', 'harmonics * 6.9999f, ' + p(.05)),
        ('0.01f), 0.1f)', '%s), %s)' % (p(.01), p(.1))),
        ('(0.95f - f0)', '(0.95f - f0 * kRateRatio)')]),
    (E + 'modal_engine.cc', [('harmonics, 0.01f)', 'harmonics, %s)' % p(.01))]),
    (E + 'additive_engine.cc', [('gain, 0.001f)', 'gain, %s)' % p(.001))]),
    # Richness taming that depends on the note as a fraction of the rate.
    (E + 'waveshaping_engine.cc', [('f0 *= harmonics;', 'f0 *= harmonics * kRateRatio;')]),
    (E + 'grain_engine.cc', [('1.0f - f0 * 24.0f', '1.0f - f0 * kRateRatio * 24.0f')]),
    (E2 + 'phase_distortion_engine.cc', [('modulator_f * 3.8f', 'modulator_f * kRateRatio * 3.8f')]),
    (E2 + 'wave_terrain_engine.cc', [('1.0f - 8.0f * f0', '1.0f - 8.0f * kRateRatio * f0')]),
    (E2 + 'virtual_analog_vcf_engine.cc', [('cutoff_modulation.Next(), 0.25f', 'cutoff_modulation.Next(), ' + x(.25))]),
    # Two-operator FM: the feedback path's smoothing.
    (E + 'fm_engine.cc', [('carrier, 0.05f)', 'carrier, %s)' % p(.05))]),
    (E2 + 'chiptune_engine.cc', [('aux_envelope_amount, 0.01f)', 'aux_envelope_amount, %s)' % p(.01))]),
    # Chorus: delay lengths in samples, LFO steps per sample.
    (FX + 'ensemble.h', [
        ('+= 67289;', '+= %d;' % round(67289 * R)), ('+= 589980;', '+= %d;' % round(589980 * R)),
        ('depth_ * 160.0f', 'depth_ * ' + n(160)), ('depth_ * 16.0f', 'depth_ * ' + n(16)),
        ('+ 192,', '+ %s,' % n(192), 6)]),
    # Diffuser of the particle model: delay lengths and LFO.
    (FX + 'diffuser.h', [('Reserve<%d' % k, 'Reserve<%d' % round(k / R)) for k in (126, 180, 269, 444, 1653, 2010, 3411)] + [
        ('400.0f, LFO_1, 43.0f', '%s, LFO_1, %s' % (n(400), n(43))),
        ('3070.0f, LFO_1, 340.0f', '%s, LFO_1, %s' % (n(3070), n(340))),
        ('0.3f / 48000.0f', '0.3f / %s' % n(48000)), ('klp = 0.75f', 'klp = ' + p(.75))]),
    # Grains per second, not per sample.
    (E + 'particle_engine.cc', [('(1.0f / kNumParticles)', '(kRateRatio / kNumParticles)')]),
    ('plaits/dsp/noise/particle.h', [('*aux++ += s;', '*aux++ += s * %s;' % n(1))]),
    # Noise: the clocked part has a fixed clock in hertz, the raw part does not.
    ('plaits/dsp/noise/clocked_noise.h', [
        ('4.0f * (frequency - 0.25f)', '4.0f * (frequency * %s - 0.25f)' % n(1)),
        ('raw_amount * (raw_sample - this_sample)', 'raw_amount * (raw_sample * %s - this_sample)' % WHITE)]),
    (E + 'noise_engine.cc', [('* 40.0f * f0)', '* 40.0f * kRateRatio * f0)')]),
    (E + 'swarm_engine.h', [
        ('filter_coefficient_ = 0.5f;', 'filter_coefficient_ = %s;' % p(.5)),
        ('filter_coefficient_ *= 0.95f;', 'filter_coefficient_ *= %.7gf;' % (.95 ** R)),
        ('0.5f - filter_coefficient_', p(.5) + ' - filter_coefficient_')]),
    # String and modal.
    (E + 'string_engine.cc', [('Read(14)', 'Read(13)')]),
    (PM + 'string.cc', [('0.06f + 0.94f * brightness * brightness;',
                         '1.0f - powf(\n      0.94f - 0.94f * brightness * brightness, %.7gf);' % R)]),
    (PM + 'string_voice.cc', [('Dust(dust_f)', '%s * Dust(min(dust_f * %s, 1.0f))' % (n(1), x(1))),
        ('2.0f * Random::GetFloat() - 1.0f', '%s * (2.0f * Random::GetFloat() - 1.0f)' % WHITE)]),
    (PM + 'modal_voice.cc', [
        ('Dust(dust_f)', '%s * Dust(min(dust_f * %s, 1.0f))' % (n(1), x(1))),
        ('cutoff * cutoff * 24.0f', 'cutoff * cutoff * %.7gf' % (24 / R / R))]),
    (PM + 'resonator.cc', [('1.0f + mode_frequency * q', '1.0f + mode_frequency * kRateRatio * q'),
                           ('#include "plaits/resources.h"', '#include "plaits/resources.h"\n#include "plaits/dsp/dsp.h"')]),
    # Drums.
    (E + 'bass_drum_engine.cc', [('1.0f - 16.0f * f0', '1.0f - 16.0f * kRateRatio * f0')]),
    (D + 'analog_bass_drum.h', [
        ('scale = 0.001f / f0', 'scale = 0.001f / (f0 * kRateRatio)'),
        ('1.0f + q * f)', '1.0f + q * f * kRateRatio)')]),
    (D + 'synthetic_bass_drum.h', [
        ('in, 0.5f, 0.1f)', 'in, %s, %s)' % (p(.5), p(.1))), ('lp_, 0.04f)', 'lp_, %s)' % p(.04)),
        ('sample, 0.05f)', 'sample, %s)' % p(.05)), ('lp_, 0.005f)', 'lp_, %s)' % p(.005)),
        ('0.5f, 0.002f)', '0.5f, %s)' % p(.002)), ('envelope_lp_f = 0.1f', 'envelope_lp_f = ' + p(.1)),
        ('1.0f - 8.0f * f0', '1.0f - 8.0f * kRateRatio * f0')]),
    (D + 'analog_snare_drum.h', [
        ('1.0f - 0.0017f', '1.0f - ' + x(.0017)),
        ('1.0f + f[i] * (', '1.0f + f[i] * kRateRatio * ('),
        # This filter leaves only the edges of the click; what the resonators
        # hear is the area (1 - c) / c under each edge, so that is kept.
        ('pulse, 0.75f)', 'pulse, %.7gf)' % (1 / (1 + (.25 / .75) / R))),
        ('f_noise * 1.5f', 'f_noise * kRateRatio * 1.5f'),
        ('snappy * 2.0f;', 'snappy * 2.0f * %s;' % WHITE)]),
    (D + 'synthetic_snare_drum.h', [
        ('(0.125f - f0)', '(0.125f - f0 * kRateRatio)'),
        ('noise = stmlib::Random::GetFloat();', 'noise = stmlib::Random::GetFloat() * %s;' % WHITE)]),
    (D + 'hi_hat.h', [
        ('1.0f - 0.003f', '1.0f - ' + x(.003)), ('1.0f - 0.0025f', '1.0f - ' + x(.0025)),
        ('f0 / (0.01f + f0)', 'f0 / (%s + f0)' % x(.01))]),
    # Speech.
    ('plaits/dsp/oscillator/oscillator.h', [
        ('lp_state_ += 0.25f *', 'lp_state_ += %s *' % p(.25)),
        ('*out++ = 4.0f * lp_state_;', '*out++ = %s * lp_state_;' % n(4))]),
    ('plaits/dsp/speech/sam_speech_synth.cc', [
        ('frequency >= 0.0625f', 'frequency >= ' + x(.0625)), ('frequency = 0.0625f', 'frequency = ' + x(.0625)),
        ('3.0f * frequency', '%s * frequency' % n(3))]),
    ('plaits/dsp/speech/lpc_speech_synth_controller.cc', [
        ('rate_ratio / 6.0f', 'rate_ratio / ' + n(6)), ('7.0f * frequency', '%s * frequency' % n(7))]),
]

# What M24 doesn't ship: the speech model's word banks and the reader for them, and the six-operator models' patches,
# whose origin isn't free to use. (file, first text to go, the text to stop before)
CUTS = [
    ('plaits/dsp/speech/lpc_speech_synth_controller.cc', '/* static */\nconst uint8_t LPCSpeechSynthWordBank::energy_lut_',
     'void LPCSpeechSynthController::Init('),
    ('plaits/dsp/speech/lpc_speech_synth_controller.h', 'class BitStream {', 'const int kLPCSpeechSynthNumVowels'),
    ('plaits/dsp/speech/lpc_speech_synth_controller.h', 'struct LPCSpeechSynthWordBankData {',
     'class LPCSpeechSynthController {'),
    ('plaits/dsp/engine/speech_engine.cc', '  } else {\n    // Change phonemes/words for LPC.',
     '}\n\n}  // namespace plaits'),
    ('plaits/resources.cc', 'const uint8_t syx_bank_0[]', 'const float lut_sine[]'),
]
MORE = [
    # Each of PLUCK's three strings can ring on under the next strike. Watch the energy in each loop separately,
    # before the output limiter, and normalize the DC blocker only if the string stops dying away (PIN.md).
    (PM + 'string_voice.cc', [('if (trigger || sustain) {', 'if (trigger || sustain) {\n    string_.Strike();')]),
    (PM + 'string.h', [
        ('  void Reset();', '  void Reset();\n  void Strike();'),
        ('  float delay_;', '''  float feedback_;
  float energy_;
  float previous_energy_;
  size_t frames_;

  float delay_;''')]),
    (PM + 'string.cc', [
        ('  src_phase_ = 0.0f;', '''  src_phase_ = 0.0f;
  Strike();
}

void String::Strike() {
  feedback_ = 1.0f;
  energy_ = previous_energy_ = 0.0f;
  frames_ = 0;'''),
        ('  if (non_linearity_amount <= 0.0f) {', '''  // M24: compare successive five-second windows. Leave a decaying
  // string alone. Once it levels out or grows, keep the DC blocker's
  // peak gain at unity with (1 + pole) / 2 until the next strike.
  if (frames_ >= 5 * kCorrectedSampleRate) {
    if (previous_energy_ > 0.0f && energy_ >= 0.995f * previous_energy_) {
      feedback_ = 1.0f - 10.0f / kSampleRate;
    }
    previous_energy_ = energy_;
    energy_ = 0.0f;
    frames_ = 0;
  }
  frames_ += size;

  if (non_linearity_amount <= 0.0f) {'''),
        # At full length the crossfade can round brightness just above one. Keep powf's base nonnegative.
        ('0.94f - 0.94f * brightness * brightness,', 'max(0.0f, 0.94f - 0.94f * brightness * brightness),'),
        ('      string_.Write(s);', '      energy_ += s * s;\n      string_.Write(s * feedback_);')]),
    ('plaits/dsp/speech/lpc_speech_synth_controller.cc', [
        ('Init(LPCSpeechSynthWordBank* word_bank)', 'Init()'), ('  word_bank_ = word_bank;\n  \n', ''),
        ('  if (bank != -1) {\n    bool reset_everything = word_bank_->Load(bank);\n    if (reset_everything) {\n'
         '      playback_frame_ = -1;\n      last_playback_frame_ = -1;\n    }\n  }\n  \n', ''),
        ('bank == -1\n      ? kLPCSpeechSynthNumVowels\n      : word_bank_->num_frames()', 'kLPCSpeechSynthNumVowels'),
        ('bank == -1\n      ? phonemes_\n      : word_bank_->frames()', 'phonemes_'),
        ('    if (bank == -1) {\n', '    {\n'),
        (' else {\n      word_bank_->GetWordBoundaries(\n          address,\n          &playback_frame_,\n'
         '          &last_playback_frame_);\n    }', ''),
        ('        bool back_to_scan_mode = bank == -1 || free_running;\n'
         '        playback_frame_ = back_to_scan_mode ? -1 : last_playback_frame_;\n', '        playback_frame_ = -1;\n'),
        ('    bool free_running,\n', ''), ('    int bank,\n', '')]),
    ('plaits/dsp/speech/lpc_speech_synth_controller.h', [
        ('Init(LPCSpeechSynthWordBank* word_bank)', 'Init()'), ('  LPCSpeechSynthWordBank* word_bank_;\n  \n', ''),
        ('      bool free_running,\n', ''), ('      int bank,\n', '')]),
    ('plaits/dsp/engine/speech_engine.cc', [
        ('#include "plaits/dsp/speech/lpc_speech_synth_words.h"\n\n', ''),
        ('  lpc_speech_synth_word_bank_.Init(\n      word_banks_,\n      LPC_SPEECH_SYNTH_NUM_WORD_BANKS,\n'
         '      allocator);\n', ''),
        ('Init(&lpc_speech_synth_word_bank_)', 'Init()'),
        ('  word_bank_quantizer_.Init(LPC_SPEECH_SYNTH_NUM_WORD_BANKS + 1, 0.1f, false);\n', ''),
        ('  lpc_speech_synth_word_bank_.Reset();\n', ''),
        ('  if (group <= 2.0f) {', '  // M24: up to 2 only; above it were the word banks, which it leaves out.\n  {'),
        ('          parameters.trigger & TRIGGER_UNPATCHED,\n          parameters.trigger & TRIGGER_RISING_EDGE,\n'
         '          -1,\n', '          parameters.trigger & TRIGGER_RISING_EDGE,\n'),
        ('      out[i] += (temp_buffer_[1][i] - out[i]) * blend;\n    }\n',
         '      out[i] += (temp_buffer_[1][i] - out[i]) * blend;\n    }\n  }\n')]),
    ('plaits/dsp/engine/speech_engine.h', [
        ('#include "stmlib/dsp/hysteresis_quantizer.h"\n\n', ''),
        ('  stmlib::HysteresisQuantizer2 word_bank_quantizer_;\n  \n', ''),
        ('  LPCSpeechSynthWordBank lpc_speech_synth_word_bank_;\n', '')]),
    ('plaits/resources.h', [
        ('extern const uint8_t* const fm_patches_table[];\n\n', '')] + [
        ('extern const uint8_t syx_bank_%d[];\n' % k, '') for k in (0, 1, 2)] + [
        ('#define SYX_BANK_%d %d\n#define SYX_BANK_%d_SIZE 4096\n' % (k, k, k), '') for k in (0, 1, 2)]),
    # The random numbers: one state for the whole program in the original. Here each thread has its own, which M24 puts in
    # place before a voice renders and takes back after, so every M24 has a sequence of its own (../m24_voice.cpp).
    ('stmlib/utils/random.h', [('  static uint32_t rng_state_;', '  static thread_local uint32_t rng_state_;')]),
    ('stmlib/utils/random.cc', [('uint32_t Random::rng_state_', 'thread_local uint32_t Random::rng_state_')]),
    # A chip's arpeggio goes on from one voice to the next (../m24_voice.cpp): its place can be kept and put back.
    ('plaits/dsp/engine2/arpeggiator.h', [
        ('#include "stmlib/utils/random.h"\n', '#include <string.h>\n\n#include "stmlib/utils/random.h"\n'),
        ('  void set_mode(ArpeggiatorMode mode) {',
         '  // M24: where it is, in 12 bytes; a direction of 0 there is none yet.\n'
         '  void Keep(uint8_t* place) const {\n    const int32_t is[3] = { note_, octave_, direction_ };\n'
         '    memcpy(place, is, sizeof(is));\n  }\n'
         '  void Restore(const uint8_t* place) {\n    int32_t was[3];\n    memcpy(was, place, sizeof(was));\n'
         '    if (was[2] != 0) {\n      note_ = was[0];\n      octave_ = was[1];\n      direction_ = was[2];\n    }\n  }\n'
         '  \n  void set_mode(ArpeggiatorMode mode) {')]),
    ('plaits/dsp/engine2/chiptune_engine.h', [
        ('  inline void set_envelope_shape(', '  Arpeggiator* arpeggiator() { return &arpeggiator_; }\n  \n'
         '  inline void set_envelope_shape(')]),
    # The build for a computer, not the original hardware's.
    ('stmlib/stmlib.h', [('#ifndef TEST', '#if 0'), ('#endif  // TEST', '#endif')]),
    ('stmlib/dsp/dsp.h', [('#ifdef TEST', '#if 1', 2)]),
]

# What a file of the source is called here. The names of the source's maker and of its product are on no file, and the
# namespaces are M24's, so that they can't meet another copy of the same code in the engine.
RENAMES = [('"plaits/', '"m24/models/'), ('"stmlib/', '"m24/models/stmlib/'), ('PLAITS_', 'M24_MODELS_'),
           ('STMLIB_', 'M24_STMLIB_')]
NAMES = [(r'\bnamespace plaits\b', 'namespace m24'), (r'\bplaits::', 'm24::'),
         (r'\bnamespace stmlib\b', 'namespace m24lib'), (r'\bstmlib::', 'm24lib::')]
ENGINES = {'engine': ('additive', 'bass_drum', 'chord', 'fm', 'grain', 'hi_hat', 'modal', 'noise', 'particle',
                      'snare_drum', 'speech', 'string', 'swarm', 'virtual_analog', 'waveshaping', 'wavetable'),
           'engine2': ('chiptune', 'phase_distortion', 'string_machine', 'virtual_analog_vcf', 'wave_terrain')}
ROOTS = ['plaits/dsp/%s/%s_engine.cc' % (folder, name) for folder, names in ENGINES.items() for name in names] + [
    'plaits/dsp/envelope.h', 'plaits/dsp/fx/low_pass_gate.h', 'stmlib/dsp/limiter.h']


def replaced(name, text, edits):
    for edit in edits:
        old, new, count = (edit + (1,))[:3]
        if text.count(old) != count:
            sys.exit('%s: expected %d of %r, found %d' % (name, count, old, text.count(old)))
        text = text.replace(old, new)
    return text


def made(source):
    """{path under models/: text}"""
    texts = {}

    def read(name):
        """The file, changed; and every file it includes, and the .cc of each header that has one."""
        if name in texts:
            return
        text = open(os.path.join(source, name), encoding='utf-8').read()
        for path, edits in EDITS:
            if path == name:
                text = replaced(name, text, edits)
        for path, first, stop in CUTS:
            if path == name:
                if text.count(first) != 1:
                    sys.exit('%s: expected one %r' % (name, first))
                start = text.index(first)
                text = text[:start] + text[text.index(stop, start):]
        for path, edits in MORE:
            if path == name:
                text = replaced(name, text, edits)
        texts[name] = text
        for other in re.findall(r'#include "((?:plaits|stmlib)/[^"]+)"', text):
            read(other)
        body = name[:-2] + '.cc'
        if name.endswith('.h') and os.path.exists(os.path.join(source, body)):
            read(body)

    for root in ROOTS:
        read(root)
    read('plaits/dsp/speech/lpc_speech_synth_phonemes.cc')
    changed = {name for name, _ in EDITS}
    unused = {name for name in changed if name not in texts}
    if unused:
        sys.exit('changed, but in none of the models: ' + ', '.join(sorted(unused)))
    out = {}
    for name, text in texts.items():
        for old, new in RENAMES:
            text = text.replace(old, new)
        for old, new in NAMES:
            text = re.sub(old, new, text)
        out[re.sub('^plaits/', '', name)] = text
    out['stmlib/LICENSE'] = open(os.path.join(source, 'stmlib/LICENSE'), encoding='utf-8').read()
    return out


def main():
    check = sys.argv[2:] == ['--check']
    if len(sys.argv) < 2 or (sys.argv[2:] and not check):
        sys.exit(__doc__)
    files = made(sys.argv[1])
    there = {os.path.relpath(os.path.join(folder, name), os.path.join(HERE, 'models'))
             for folder, _, names in os.walk(os.path.join(HERE, 'models')) for name in names}
    if check:
        wrong = [name for name, text in sorted(files.items())
                 if name not in there or open(os.path.join(HERE, 'models', name), encoding='utf-8').read() != text]
        wrong += sorted(there - set(files))
        if wrong:
            sys.exit('not what make-models.py writes: ' + ', '.join(wrong))
        print('%d files as made' % len(files))
        return
    if there - set(files):
        sys.exit('no longer made, delete them first: ' + ', '.join(sorted(there - set(files))))
    for name, text in files.items():
        path = os.path.join(HERE, 'models', name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'w', encoding='utf-8').write(text)
    print('%d files, %d replacements for the rate' % (len(files), sum((e + (1,))[2] for _, es in EDITS for e in es)))


if __name__ == '__main__':
    main()
