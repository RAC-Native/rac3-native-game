// The levels' ambient particles (mrp_particles.cpp kLines: rac1's "particles" lines of its level files, as a table): our choice,
// made by looking at each level (docs/particles.md "What a level has"). Level numbers and parameters only, nothing from the disc.
// {level, kind, density, wind x, wind y (units a second, the world's axes), gust, the fog colour's share in the colour}
{1, kDust, 1.0f, 0.9f, 0.3f, 1.0f, 0.5f},    // Veldin: sand on the wind
{2, kMotes, 1.3f, 0.0f, 0.0f, 0.0f, 0.0f},   // Florana: specks in the light under the trees
{2, kFireflies, 0.6f, 0.0f, 0.0f, 0.0f, 0.0f},
{5, kFireflies, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f},  // Daxx: the jungle at night
{8, kDust, 1.2f, 0.1f, 0.0f, 0.0f, 0.7f},    // Aquatos: the sea's specks, the colour of its water
{9, kDust, 1.6f, 1.6f, 0.6f, 1.0f, 0.25f},    // Tyhrranosis: the sand storm's haze
{14, kAsh, 1.0f, 0.4f, 0.2f, 0.0f, 0.4f},    // Koros: ash in the dark
{17, kAsh, 0.7f, 0.3f, 0.0f, 0.0f, 0.4f},    // the crash site
{18, kDust, 1.2f, 1.0f, -0.4f, 1.0f, 0.6f},  // Aridia: the desert's sand
{19, kFireflies, 0.8f, 0.0f, 0.0f, 0.0f, 0.0f},  // Qwark's hideout: the swamp
{28, kDust, 0.8f, 0.0f, 0.0f, 0.0f, 0.7f},   // Aquatos's sewers
