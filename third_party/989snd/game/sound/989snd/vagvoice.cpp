// Copyright: 2021 - 2024, Ziemas
// SPDX-License-Identifier: ISC
#include "vagvoice.h"

#include <stdexcept>

#include "util.h"

#include "../common/voice.h"

namespace snd {
VoiceManager::VoiceManager(Synth& synth) : mSynth(synth) {
  mPanTable = normalPanTable;
  mMasterVol.fill(0x400);
  mGroupDuck.fill(0x10000);
}

void VoiceManager::StartTone(std::shared_ptr<VagVoice> voice) {
  s16 left = AdjustVolToGroup(voice->basevol.left, voice->group);
  s16 right = AdjustVolToGroup(voice->basevol.right, voice->group);

  voice->SetVolume(left >> 1, right >> 1);
  voice->SetReverb((voice->tone.Flags & 0x11) != 0, (voice->tone.Flags & 0x10) != 0);

  std::pair<s16, s16> note = PitchBend(voice->tone, voice->current_pb, voice->current_pm,
                                       voice->start_note, voice->start_fine);

  auto pitch =
      PS1Note2Pitch(voice->tone.CenterNote, voice->tone.CenterFine, note.first, note.second);

  voice->SetPitch(pitch);
  voice->SetAsdr1(voice->tone.ADSR1);
  voice->SetAsdr2(voice->tone.ADSR2);

  voice->SetSample((u16*)(voice->tone.Sample));

  voice->KeyOn();

  CleanVoices();
  mVoices.emplace_front(voice);
  mSynth.AllocVoice(*voice, voice->group, voice->tone.Priority);  // rac1: its SPU2 voice's core
  mSynth.AddVoice(voice);
}
VolPair VoiceManager::MakeVolume(int vol1, int pan1, int vol2, int pan2, int vol3, int pan3) {
  // Scale up as close as we can to max positive 16bit volume
  // I'd have just used shifting but I guess this does get closer

  s32 vol = vol1 * 258;
  vol = (vol * vol2) / 0x7f;
  vol = (vol * vol3) / 0x7f;

  // volume accurate up to here for sure
  if (vol == 0) {
    return {0, 0};
  }

  if (mStereoOrMono == 1) {
    return {(s16)vol, (s16)vol};
  }

  int total_pan = pan1 + pan3 + pan2;
  while (total_pan >= 360) {
    total_pan -= 360;
  }

  while (total_pan < 0) {
    total_pan += 360;
  }

  if (total_pan >= 270) {
    total_pan -= 270;
  } else {
    total_pan += 90;
  }

  // fmt::print("total pan {}\n", total_pan);
  s16 lvol = 0;
  s16 rvol = 0;

  // TODO Presumable for the purposes of some effects this function needs
  // to know the sign of the previous volume so that it can maintain
  // it. (For surround audio positioning?)

  if (total_pan < 180) {
    lvol = (mPanTable[total_pan].left * vol) / 0x3fff;
    rvol = (mPanTable[total_pan].right * vol) / 0x3fff;
  } else {
    rvol = (mPanTable[total_pan - 180].left * vol) / 0x3fff;
    lvol = (mPanTable[total_pan - 180].right * vol) / 0x3fff;
  }

  // TODO rest of this function
  // there is a whole bunch of math depending on what the volume was previously?

  return {lvol, rvol};
}

VolPair VoiceManager::MakeVolumeB(int sound_vol,
                                  int velocity_volume,
                                  int pan,
                                  int prog_vol,
                                  int prog_pan,
                                  int tone_vol,
                                  int tone_pan) {
  // Scale up as close as we can to max positive 16bit volume
  // I'd have just used shifting but I guess this does get closer

  s32 vol = sound_vol * 258;
  vol = (vol * velocity_volume) / 0x7f;
  vol = (vol * prog_vol) / 0x7f;
  vol = (vol * tone_vol) / 0x7f;

  // volume accurate up to here for sure
  if (vol == 0) {
    return {0, 0};
  }

  if (mStereoOrMono == 1) {
    return {(s16)vol, (s16)vol};
  }

  int total_pan = pan + tone_pan + prog_pan;
  while (total_pan >= 360) {
    total_pan -= 360;
  }

  while (total_pan < 0) {
    total_pan += 360;
  }

  if (total_pan >= 270) {
    total_pan -= 270;
  } else {
    total_pan += 90;
  }

  // fmt::print("total pan {}\n", total_pan);
  s16 lvol = 0;
  s16 rvol = 0;

  // TODO Presumable for the purposes of some effects this function needs
  // to know the sign of the previous volume so that it can maintain
  // it. (For surround audio positioning?)

  if (total_pan < 180) {
    lvol = (mPanTable[total_pan].left * vol) / 0x3fff;
    rvol = (mPanTable[total_pan].right * vol) / 0x3fff;
  } else {
    rvol = (mPanTable[total_pan - 180].left * vol) / 0x3fff;
    lvol = (mPanTable[total_pan - 180].right * vol) / 0x3fff;
  }

  // TODO rest of this function
  // there is a whole bunch of math depending on what the volume was previously?

  return {lvol, rvol};
}

// rac3: Ratchet & Clank 3's driver (its IRX's 0x1b82c) squares the group's master volume and its duck, not the
// voice's volume: modifier = (master * master / 0x400) * duck' >> 16 (duck' = duck * duck >> 16 between 1 and 0xffff),
// the volume (clamped to 0x7ffe) * modifier / 0x400, truncated to 16 bits. Upstream (Jak's version): the volume times
// master * duck / 0x10000 / 0x400, then squared (/ 0x7ffe).
s16 VoiceManager::AdjustVolToGroup(s16 involume, int group) {
  s32 volume = involume;
  if (group >= 15)
    return volume;

  if (volume >= 0x7fff)
    volume = 0x7ffe;

  u32 duck = static_cast<u32>(mGroupDuck[group]);
  if (duck - 1 <= 0xfffe) {
    duck = (duck * duck) >> 16;
  }
  s32 master = mMasterVol[group] * mMasterVol[group];
  master /= 0x400;
  s32 modifier = static_cast<s32>((static_cast<u32>(master) * duck) >> 16);
  s32 out = volume * modifier;
  out /= 0x400;
  return static_cast<s16>(out);
}

// rac3: the duckers (the IRX's 0x60 -> 0x1bd48, ticked by 0x1bad8 every 4th tick of the driver's loop 0xffe8): four of
// them, each {source group, target group mask, level, attack, release, current} (0x25c28, 24 bytes each). The attack
// and release given as times become steps: (0x10000 - level) / max(1, time * 30 >> 16), 1 at least. `p` null: the
// ducker off (its source -1).
void VoiceManager::SetDucker(int index, const s32* p) {
  if (index < 0 || index >= 4)
    return;
  Ducker& d = mDuckers[index];
  if (p == nullptr) {
    d.source = -1;
    return;
  }
  d.source = p[0];
  d.targets = static_cast<u32>(p[1]);
  d.level = p[2];
  auto step = [&](s32 t) {
    s32 ticks = static_cast<s32>(static_cast<u32>(t) * 30u) >> 16;
    if (ticks == 0)
      ticks = 1;
    s32 s = (0x10000 - d.level) / ticks;
    return s == 0 ? 1 : s;
  };
  d.attack = step(p[3]);
  d.release = step(p[4]);
  d.current = 0x10000;
}

// rac3: the IRX's 0x1bad8: the groups sounding (a voice keyed on whose owner, a sound or a stream, is not paused), each ducker moved
// towards its level (its source sounding) or back to 0x10000, each group's duck the lowest of the duckers targeting it;
// the voices of the groups whose duck changed given their volume again (0x1b8e0). Returns the groups changed.
u32 VoiceManager::DuckerTick() {
  u32 sounding = mExternalSounding;
  CleanVoices();
  for (auto& p : mVoices) {
    auto v = p.lock();
    if (v != nullptr && !v->paused && !v->Dead() && v->group < 32) {
      sounding |= 1u << v->group;
    }
  }
  std::array<s32, 15> duck;
  duck.fill(0x10000);
  for (Ducker& d : mDuckers) {
    if (d.source == -1)
      continue;
    u32 targets = 0;
    if (d.source >= 0 && d.source < 32 && (sounding & (1u << d.source)) != 0) {
      if (d.current != d.level) {
        d.current -= d.attack;
        if (d.current < d.level)
          d.current = d.level;
      }
      targets = d.targets;
    } else if (d.current != 0x10000) {
      d.current += d.release;
      if (static_cast<u32>(d.current) > 0x10000u)
        d.current = 0x10000;
      targets = d.targets;
    }
    for (int g = 0; g < 15; g++) {
      if ((targets & (1u << g)) != 0 && d.current < duck[g])
        duck[g] = d.current;
    }
  }
  u32 changed = 0;
  for (int g = 0; g < 15; g++) {
    if (mGroupDuck[g] != duck[g]) {
      mGroupDuck[g] = duck[g];
      changed |= 1u << g;
    }
  }
  if (changed != 0) {
    for (auto& p : mVoices) {
      auto v = p.lock();
      if (v == nullptr || v->paused || v->group >= 32 || (changed & (1u << v->group)) == 0)
        continue;
      s16 left = AdjustVolToGroup(v->basevol.left, v->group);
      s16 right = AdjustVolToGroup(v->basevol.right, v->group);
      v->SetVolume(left >> 1, right >> 1);
    }
  }
  return changed;
}

void VoiceManager::SetMasterVol(u8 group, s32 volume) {
  if (mMasterVol[group] == volume) {
    return;
  }
  mMasterVol[group] = volume;

  for (auto& p : mVoices) {
    auto voice = p.lock();
    if (voice == nullptr || voice->paused) {
      continue;
    }

    if (voice->group == group) {
      s16 left = AdjustVolToGroup(voice->basevol.left, voice->group);
      s16 right = AdjustVolToGroup(voice->basevol.right, voice->group);

      voice->SetVolume(left >> 1, right >> 1);
    }
  }
}

void VoiceManager::Pause(std::shared_ptr<VagVoice> voice) {
  voice->SetVolume(0, 0);
  voice->SetPitch(0);
  voice->paused = true;
}

void VoiceManager::Unpause(std::shared_ptr<VagVoice> voice) {
  s16 left = AdjustVolToGroup(voice->basevol.left, voice->group);
  s16 right = AdjustVolToGroup(voice->basevol.right, voice->group);

  voice->SetVolume(left >> 1, right >> 1);

  std::pair<s16, s16> note = PitchBend(voice->tone, voice->current_pb, voice->current_pm,
                                       voice->start_note, voice->start_fine);

  auto pitch =
      PS1Note2Pitch(voice->tone.CenterNote, voice->tone.CenterFine, note.first, note.second);

  voice->SetPitch(pitch);
  voice->paused = false;
}

};  // namespace snd
