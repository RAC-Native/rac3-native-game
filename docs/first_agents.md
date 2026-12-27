# First Agents

## Read in code and on the player's disc

Addresses below use the North American level 1 overlay for the released weapon and level 7 for the cut robot.
The level 1 class table at 0x2f6880 and the generated level1.cpp identify the glove (6226, 0x35c9f0),
egg (6227, 0x35cec8), maker (0x3c0f78) and agent (6874, 0x3bd298). The corresponding level 7
agent update is 0x3c08f0. Class 6228 starts at 0x35a4f8.

### Movement and attacks

Both updates switch on moby +0x20. P below is the private block at moby +0x68, allocated with
0x380 bytes by the released maker. The updates share P+0x140 (target), +0x144 (lifetime),
+0x180 (steering point), +0x1d0 (object being followed) and moby +0x48 (animation rate).

| Released, table 0x2bf070 | Cut, table 0x2c0290 | Observed control flow |
| --- | --- | --- |
| 0, 1 | 0, 1 | choose a stationary sequence, wait or return to movement |
| 3 | 3 | follow the player, steer, test obstacles |
| 5 | 5 | pursue a target, check for loss and proximity |
| 9, 10 | 7, 8 | two obstacle / jump paths, selected by height, return to 3 |
| 11 | — | approach P+0x320 vertically and switch to pursuit |
| 12–15, 17 | — | alternate movement and idle branches, including the round-world path through 0x3bd258 |
| 2, 4, 6–8, 16 | 2, 4, 6 | common tail in the ordinary switch |

Guards bypass that ordinary switch. At weapon row byte +1 >= 3 (V4 onward), the maker checks four
slots at 0x1e2280, sets P+0x13c, requests sequence 9, stores the slot at P+0x15c and starts in 16.
0x3bf25c handles 16 (30-tick startup), 6 (approach), 7 (maintain formation and fire), 8 (leave
formation). It indexes position vectors by slot and moves in 3D via 0x445208. The maker selects
model parts via moby +0x7c. The same class is used throughout. 0x3c2068 releases the slot,
removes the agent from targeting and the eight-agent list, adjusts the count and deletes it.

The maker samples follow speed in [6.5, 8] at P+0x310 and chase speed in [5.5, 6.5] at +0x314.
The released calls to 0x458a70 use these divided by 60 (0x3bd908, 0x3bec6c). The cut calls at
0x35a5cc and 0x35b5b4 both pass 2.5/60. The 12 passed to the path helpers is common to both.
The released acquisition calls include a range of 25 at spawn and 30 in 0x3c0128, versus 20
at 0x35bae0. The released update also validates flags, class and state, tests contact, and
checks distance below 2 in pursuit (0x3bf08c), versus 1.5 at 0x35b910. P+0x344 is a chase timer.

The current row is 0x2c5640 + 0xf0 times the byte at 0x142617. Its +1 is zero based and +0x6c
is the damage float. This is a live lookup, including later upgrades. Level 1 has eight consecutive versions at rows 0x57–0x5e.

| Version | Released path |
| --- | --- |
| V1 | 0x3c2140 calls the effect at 0x32fe90 then radial damage at 0x443648 with radius 2 and row damage (0x3c22e4). |
| V2–V4 | On attack, 0x395480 makes class 0x1893 using P+0x308. Its update 0x394068 uses row damage, including at 0x39460c. Ranged fire at 0x3c0918 uses 0.03 times row damage with individual or shared ammunition. |
| V5 and above | 0x3914c0 makes class 0x188f. Its update 0x390ee0 reads row damage at 0x391270. State 7 can also fire from two joints through 0x3441d0 with 0.25 times row damage (0x3c0c88). |

The robot's 0x35bbf0 branches on zero versus any upgrade. At zero it calls **only** the effect
(0x32cc58 in level 7) before cleanup. It omits the radial hit entirely. Every upgrade takes the
0x392060 path, equivalent to 0x3914c0, without the released owner transfer. There is no matching
middle tier or ranged attack. The old kNeverSet load at 0x35bb1c participates in animation
selection, outside this damage path.

### Sequences, attachments and audio

The cut model has 35 joints and nine sequences. The released model has 72 joints and ten sequences. The robot's
sequence table starts at +0x48 and ends just before four bytes of padding at +0x6c.
Its update requests 1, 4 and 5 in stationary choices, 2 in the transition to waiting, 3 while
moving, 8 entering the jump, 7 during it and 6 on the return path. Sequence 0 is also the
alternate choice after 0x35bb1c. There is no sequence 9 or separate contact attack animation.
0x437698 follows the model's +0x1c path table. The robot has four paths. The released code
uses 0, 2 and 3 for effects and 8 or 6 and 7 for firing. Those last three indices would run
off the robot's table.

The five robot sound records at model +0x28 (stride 0x20) match released slots 0–4.
0x4a7200 checks the count at +0x0d. The maker plays 3, the basic end plays 0. The released
update also plays 7 and 8 on shots and maintains 9 for flight. Sequence 2 has three events
for 10, sequence 3 has events for 6 and 5. See 0x456320 for the event layout after the frame
offsets. The cut sequences have no events. No direct equivalent for 1, 2 or 4 was found
in the released maker or update. The cut update makes no sound calls.

### Texture room

Both texture records specify 128×128 T8. The 128 and 64 images occupy 20,480 bytes of
core data. The 32 image occupies 1,024 bytes in GS data. The old replacement used that
last space for its CT32 palette. The released palette is shared, including on levels 1, 4 and 8.
Overwriting it would recolour unrelated textures.

## Inferences and design choices

The animation names above are inferred from the calls. The airborne loop is the closest
match for the missing guard sequence. The paired effect paths are plausible firing origins.
The cut model has no dedicated gun sockets for these shots. The missing V1 hit explains
zero damage even at contact. How often other misses come from target selection, range or
the different explosion needs gameplay evidence.

Use the released maker, update, draw and cleanup intact to follow the live weapon at every
version. Adapt the model before relocation. This avoids maintaining a second implementation
of targeting, flight, damage or timing. Keep the disc checks on the cut code and model.

## Implementation

Level 7 supplies both source models. Their sizes and FNV-1a checksums are verified before using
their offsets. The loader also verifies the cut code, base texture and palette. The agent table
and glove dispatch entries stay unchanged. Level 11 and levels without class 6874 are skipped.

Slot 9 uses the four padding bytes before the first sequence to point at a separate copy
of sequence 7's header appended to the robot model. Sharing a header would make
0x424048 relocate the same frame offsets twice. Slots 2 and 3 get new headers with the
released sound events scaled to their frame counts. Slots 0–4 retain the robot's own sounds.
The remaining sound slots come from the released agent. The joint table reuses the robot's
paired lights for the two shot origins. The model, spare headers and tables fit inside class
6874's 173,696 bytes. Nothing is installed in the class dispatch table or saved on the card.

The loader chooses the resident CT32 palette with the least squared RGB error across the
128×128 image. It decodes the CSM1 ordering first and requires an exact alpha match.
The 64×64 and 32×32 mips use 2×2 and 4×4 colour averages of the original full-resolution
image, quantized to that same palette. The only primary-file changes are the agent's palette
reference and the contents of its 32×32 upload. No shared palette or upload descriptor changes.
A disc survey of all 34 story levels found a matching upload and an opaque palette choice
in each. The per-channel RMS error on the base image was under 8 on a 0–255 scale.
Colours can vary a little between levels.

The model also takes the released texture streaming distance at +0x2d (LV 0x424418).
With only the mip changes, the robot still showed speckles when the cut model stopped
requesting its base image. The MRP fallback for this draw samples the base image even
then. Keeping it resident for the same distance as the released agent fixed the observed
breakup. The renderer is unchanged.

## Checks

A local disc check exercised the two load callbacks on all 33 eligible story levels.
The adapted model used 128,684 bytes. Only the intended model, image and palette reference
ranges changed. The check verified the three mip sizes, alpha preservation, no writes with
the option off and the exclusions for level 11 and multiplayer.

In headless play, levels 1, 4 and 8 logged successful substitution. Near and distant
screenshots on level 1 showed the robot running and in formation. Four V5 guards reached
state 7 using sequence 9. Audio state showed calls for spawn, movement, shots and flight.
This checks playback requests only. Appearance beyond the released streaming distance
and precise alignment of the two firing origins remain unverified.

With a fixed clock, matching input and First Agents off, the RAM traces and all 12
screenshots matched dev at 69e8799 byte for byte. The runs covered level 1 (3,720 frames),
level 4 (4,600) and level 8 with the intro skipped (5,750). The same checks passed against
that base with the help change from PR #78. Two fresh cards using the
[slot script](../tools/checks/menu_slots.txt) through frame 4,100 produced identical files
in all eight cases, including the occupied slot, with First Agents on and off.

For combat, the level 1 run equipped the glove, selected each version, moved near class
6306 at frame 4,040 and fired every 120 frames starting at 4,090. It sampled five enemies
(classes 6306 and 5821) and the four guard slots every two frames through 4,650. Without
firing, all five enemies kept their initial health. V1 and V5 also damaged 5821 on level 4
and both 6503 and 6504 on level 8.

The released and robot runs use the same weapon row, attack routines and damage factors.
The health traces can diverge. In this encounter V1 hit at different times, V2 and V3
landed different numbers of shots, and V4 damaged four of five watched enemies while the
released weapon damaged all five. Both used the same damage per V4 shot. Different shot
origins and animation timing could contribute. The tests do not isolate the cause.
At V5–V8 both defeated all five, with some targets taking a guard shot in one run and
explosion damage in the other. Occupied guard counts matched at every sample across all
eight versions, reaching four at V4 and above.
