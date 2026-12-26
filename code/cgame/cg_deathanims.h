// Made from the stock soldiers' death animations: rd_deathanims prints them, misc/deathanims/analyse.py
// measures them (all of it in misc/deathanims/death_animations.json). Per animation, by name and length:
// when his head drops below 60% of his standing hip height, when he has settled where he ends up,
// which way he ends up lying (degrees round from his front, + to his left), and whether it starts
// from standing (his hips at least 42 units up: the rest begin kneeling, crouched or running low).
static const struct {
    const char *name;
    float       len, headDown, settled, fallYaw;
    int         standing;
} rdDeathAnimData[] = {
    {"death_back", 1.900f, 0.2f, 0.7f, 180, 1},
    {"death_back", 1.900f, 0.3f, 0.3f, 180, 1},
    {"death_back", 0.433f, 0.2f, 0.3f, 180, 0},
    {"death_backgrenade", 1.267f, 0.4f, 0.9f, 180, 1},
    {"death_chest", 2.067f, 0.6f, 1.5f, 45, 1},
    {"death_choke", 2.333f, 0.2f, 0.3f, 180, 1},
    {"death_collapse", 1.333f, 1.0f, 1.1f, 135, 1},
    {"death_crotch", 1.933f, 1.3f, 1.4f, 45, 1},
    {"death_fall_back", 1.600f, 1.1f, 1.1f, 180, 1},
    {"death_fall_to_knees", 1.667f, 1.4f, 1.6f, -45, 1},
    {"death_frontchoke", 2.833f, 1.1f, 2.3f, 0, 1},
    {"death_frontcrouch", 0.600f, 0.3f, 0.3f, 0, 0},
    {"death_grenade", 1.933f, 0.4f, 0.8f, 0, 1},
    {"death_grenade", 1.000f, 0.6f, 0.9f, 0, 1},
    {"death_grenade_high", 1.600f, 0.8f, 1.3f, 0, 1},
    {"death_head_flyforward", 0.800f, 0.2f, 0.3f, 0, 1},
    {"death_headpistol", 1.333f, 1.2f, 1.2f, 45, 1},
    {"death_knockedup", 1.200f, 0.5f, 0.6f, 180, 1},
    {"death_left", 1.267f, 0.6f, 0.7f, 135, 1},
    {"death_mortar_flip", 1.000f, 0.6f, 0.9f, 0, 1},
    {"death_mortar_high", 2.200f, 1.4f, 2.0f, 0, 0},
    {"death_mortar_medium", 1.900f, 1.1f, 1.5f, 0, 0},
    {"death_mortar_twist", 1.700f, 0.6f, 0.7f, 135, 1},
    {"death_prone", 0.520f, 0.0f, 0.2f, 0, 0},
    {"death_right", 1.267f, 0.6f, 0.7f, -135, 1},
    {"death_run", 1.000f, 0.5f, 0.6f, -45, 1},
    {"death_run", 0.667f, 0.4f, 0.5f, -45, 1},
    {"death_run", 0.800f, 0.2f, 0.3f, 0, 1},
    {"death_shoot", 1.333f, 0.8f, 0.9f, 180, 1},
    {"death_twist", 1.267f, 0.9f, 1.0f, 0, 1},
};
