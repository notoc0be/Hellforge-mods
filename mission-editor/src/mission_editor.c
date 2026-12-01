// Mission Editor
// Edits war-table operation mission lists and patches SelectObjectives results.

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "hellforge_mod.h"

#define GEN_COUNT 3

#define GEN_MAX_AGE_MS (10u * 60u * 1000u)
#define STATUS_SHOW_MS 4000u

#define STATUS_NONE 0
#define STATUS_WORKING 1
#define STATUS_REROLLED 2
#define STATUS_REROLLED_REOPEN 3
#define STATUS_FAILED 4
#define STATUS_OFF_SHIP 5

// War-table operation settings: 25 rows x 0x490.
#define OP_TABLE_RVA 0x32FEF10u
#define OP_ROWS 25u
#define OP_ROW_SIZE 0x490u
#define OP_LIST_OFF 0x38u // mission list: entries of {u32 id, f32 weight}
#define OP_LIST_MAX 32u
// Mission table: 162 rows x 0x380 (+0 id, +0x34 kind, +0x340 name, +0x40 objective entries).
#define MISSION_TABLE_RVA 0x3773420u
#define MISSION_ROWS 162u
#define MISSION_ROW_SIZE 0x380u
#define MISSION_ROW_READ 0x364u
#define MISSION_KIND_STANDARD 1u
#define MISSION_ROW_NAME 0x340u
#define MISSION_ROW_ENTRIES 0x40u
#define MISSION_ENTRY_COUNT 32u
#define MISSION_ENTRY_SIZE 0x18u
// Objective entry class: 0 main, 1 step, 3 optional.
#define OBJECTIVE_CLASS_MAIN 0u
#define OBJECTIVE_CLASS_OPTIONAL 3u

// SelectObjectives: inputs +0x8 row, +0xC faction, +0x10 difficulty; up to 32 ids.
#define SELECT_OBJECTIVES_RVA 0x1756730u
#define COMP_OFF (-1)
#define COMP_MAX 15
#define COMP_HUD_MAX 16
#define COMP_OPTION_COLUMNS 3

#define CARD_NAME_MAX 64
#define CARD_MAIN_MAX 32
#define CARD_SIDE_MAX 32
#define OBJECTIVE_NAME_MAX 32
#define COMP_ITEM_MAX 10
#define COMP_MAIN_ITEM_MAX 4
#define COMP_SIDE_ITEM_MAX 10
#define COMP_ITEM_COUNT_MAX 15
#define COMP_PICK_STRIDE 16 // picker state = kind * 16 + index + 1
#define F_MAIN_MAX 64
#define COMP_PICK_ROWS 10
#define COMP_PICK_ROW_H 26.0f
#define COMP_PICK_W 552.0f
#define COMP_STEP_MAX 8
#define COMP_PROFILE_MAX 16

// One explicitly specified target and how many copies to generate.
typedef struct CompItem
{
    uint32_t id;
    int count;
} CompItem;

typedef void (*MissionGenFn)(void* a, void* b, void* c);

typedef struct GenSite
{
    MissionGenFn original;
    volatile LONG64 tick;
    uintptr_t a, b, c;
    volatile LONG calls;
    const char* name;
} GenSite;

typedef struct MissionRow
{
    uint32_t id;
    uint32_t enabled;
    uint32_t faction;
    uint32_t low;
    uint32_t high;
    uint32_t delta;
    uint8_t kind;
} MissionRow;

// Last viewed mission card: row, level, operation id and its objective ids.
typedef struct CardInfo
{
    void* card;
    uint32_t row;
    uint32_t level;
    uint32_t id;
    int main_count;
    int side_count;
    int main_total;
    int side_total;
    int f_main_count;
    uint32_t main_ids[CARD_MAIN_MAX];
    uint32_t side_ids[CARD_SIDE_MAX];
    uint32_t f_main_ids[F_MAIN_MAX];
    uint32_t f_main_rows[F_MAIN_MAX];
    uint8_t f_main_steps[F_MAIN_MAX];
    uint32_t f_main_step_ids[F_MAIN_MAX][COMP_STEP_MAX];
    char name[CARD_NAME_MAX];
} CardInfo;

typedef struct ObjectiveName
{
    uint32_t id;
    const char* name;
} ObjectiveName;

// Objective id -> display name; unknown ids fall back to hex.
static const ObjectiveName kObjectives[] = {
    {0xCA82B4ABu, "DESTROY EGGS"},
    {0x118C9D36u, "DESTROY SPORE LUNG"},
    {0xB3DD50BEu, "SHRIEKER NEST"},
    {0x2410CCC9u, "DESTROY INFESTED TOWER"},
    {0x02896680u, "PREVENT SPIRE GROWTH"},
    {0x62F023E9u, "SPORE SPEWER"},
    {0x0AE38890u, "DESTROY SPORE SPEWER"},
    {0xF8C79B43u, "STALKER LAIR"},
    {0x0BDED923u, "ELIMINATE BROOD COMMANDER"},
    {0xB4BAD69Fu, "ELIMINATE CHARGER"},
    {0x9D3B0F6Cu, "ELIMINATE BILE TITAN"},
    {0x0794A7C5u, "NUKE NURSERY CHAMBER"},
    {0x5A0DFF39u, "DEPLOY THUMPER"},
    {0x974681C5u, "SPREAD DEMOCRACY"},
    {0x3209B101u, "RETRIEVE MUTANT LARVA"},
    {0x2CA0E3A7u, "RECOVER SSSD"},
    {0xC312DEAEu, "RECOVER SCIENTIFIC SPECIMENS"},
    {0xAE4A299Du, "BUG HORDE"},
    {0x9C3C8BA7u, "EXTERMINATE TERMINIDS"},
    {0x196D3325u, "EXTERMINATE TERMINIDS (HIVE WORLD)"},
    {0xCB37DE71u, "SEAL BUG HOLES"},
    {0x13E63075u, "ACTIVATE TERMICIDE TOWER"},
    {0x0A7BF185u, "DEACTIVATE TERMICIDE TOWER"},
    {0x3128F60Bu, "ERADICATE MUTATED NESTS"},
    {0x258AE161u, "DEPLOY DARK FLUID"},
    {0x89EE71A8u, "PAYLOAD SITE"},
    {0x93AD02CCu, "ELIMINATE IMPALER"},
    {0xB7199EBDu, "EXTERMINATE TERMINIDS"},
    {0x586B5DAFu, "RESTART PUMPS"},
    {0xA0157C21u, "EXTRACT E-711"},
    {0xC74853F9u, "RESTART PUMPS"},
    {0xFEACBF57u, "EXTRACT ORGANIC PLASMA"},
    {0x12BB46B5u, "EXTRACT INTEL"},
    {0x6CAC3F28u, "STRATAGEM JAMMER"},
    {0xAB4F05C9u, "DETECTOR TOWER"},
    {0x6E1BDC64u, "DESTROY AIR BASE CONTROL TOWER"},
    {0xB2379BE0u, "DESTROY COUNTER-ORBITAL CANNON"},
    {0xB34E46EAu, "ANTI-AIR EMPLACEMENT"},
    {0x4418CE96u, "ANTI-AIR EMPLACEMENT(COMMANDO)"},
    {0xB454D9CAu, "MORTAR EMPLACEMENT"},
    {0xF981C2C7u, "INTERCEPT CONVOY"},
    {0x57A7C183u, "ELIMINATE DEVASTATOR"},
    {0x6C55BA02u, "ELIMINATE HULK"},
    {0x39A68999u, "CAPTURE AUTOMATON TERRITORY"},
    {0x64714D87u, "ANNEX QUARRY"},
    {0xCD693C75u, "RETRIEVE THE CHEMICALS"},
    {0xF8D506E0u, "DESTROY DROPSHIPS"},
    {0x449EE349u, "DESTROY FREIGHTERS"},
    {0xD333E28Du, "DESTROY STOCKPILED AMMUNITION"},
    {0xA8021946u, "DESTROY FUEL RESERVES"},
    {0xD1C3D38Au, "SEAF SAM-SITE (Automaton only?) (BROKEN?)"},
    {0x5F9475D5u, "ELIMINATE ANNIHILATOR TANK (BROKEN?)"},
    {0xA79C3DCFu, "DESTROY AUTOMATON COMMAND BUNKER"},
    {0xFF976E5Au, "DESTROY BIO-PROCESSORS"},
    {0xA820F81Bu, "DESTROY BIO-PROCESSORS (2)"},
    {0xBFC502E7u, "DESTROY TRANSMISSION NETWORK"},
    {0xF0C57484u, "NEUTRALIZE ORBITAL CANNON"},
    {0x75294EF5u, "GUNSHIP FACILITY"},
    {0x8F64FE61u, "ELIMINATE FACTORY STRIDER"},
    {0x32ED56BFu, "Automaton Horde"},
    {0x53A9A016u, "ERADICATE AUTOMATON FORCES"},
    {0xE4D3D6FAu, "DESTROY AUTOMATON FABRICATORS"},
    {0xC62EF090u, "OBTAIN COORDINATES"},
    {0xAF498E2Bu, "SEIZE HIGH-GRADE PLATINUM (15 minutes)"},
    {0x9C2ED570u, "SEIZE HIGH-GRADE PLATINUM (40 minutes)"},
    {0x357EACDDu, "APPROPRIATE REFINERY"},
    {0x57CF3680u, "DESTROY THE FACTORIES"},
    {0xCE65F7D9u, "COLLECT MINERAL DATA"},
    {0xED199295u, "RETRIEVE KEYCARD"},
    {0xF86CB0FCu, "ANTI-AIR EMPLACEMENT"},
    {0x943966ABu, "MORTAR EMPLACEMENT"},
    {0x24050F14u, "DEMOLISH CYBORG ASSEMBLY UNIT"},
    {0xAD8C7989u, "FLOOD HYDROGEN PIPELINE"},
    {0x551138EBu, "DESTROY COOLING TOWER"},
    {0xD45F2884u, "RAZE STRATEGIC INFRASTRUCTURE"},
    {0x1407A11Du, "ERASE TERRORIST MEMORIALS"},
    {0x81AF60FAu, "COMPROMISE AUTOMATON DEFENSES"},
    {0xFB032D72u, "Factory World: Access Point Icon"},
    {0x8FAFC9B7u, "Factory World: Gate Icon"},
    {0xCE493E55u, "TAKE DOWN OVERSHIP"},
    {0xD3328141u, "SEAF SAM-SITE (Illuminate)"},
    {0xD14250B3u, "Illuminate: Upload Data"},
    {0x176A64E1u, "Illuminate: Retrieve Artifact"},
    {0x690BD9FCu, "DESTROY HARVESTER"},
    {0x336FBB54u, "Illuminate: Horde"},
    {0xCF694E9Du, "Illuminate: Eradicate Forces (City Only)"},
    {0x92944663u, "DESTROY ILLUMINATE WARP SHIP"},
    {0x83ABC774u, "RAISE FLAG OF SUPER EARTH"},
    {0x705A3031u, "DESTROY MONOLITH"},
    {0x480F48F9u, "ELIMINATE OVERSEERS"},
    {0x1B76D511u, "DISMANTLE WARP GATEWAY"},
    {0x0C3F8046u, "COGNITIVE DISRUPTOR"},
    {0xD7FC4821u, "Illuminate: Grave Robbing"},
    {0xFCE6DB1Cu, "Illuminate: Destroy Texts"},
    {0x891B274Cu, "DESTROY LASER OBELISK"},
    {0x30A185C9u, "DISRUPT EXOSPIRE CORE"},
    {0xDC8858F8u, "Illuminate: Lightning Rod"},
    {0x06C45D81u, "Illuminate: Brainwashed Citizens"},
    {0x8C6C5096u, "DISRUPT SHIELD GENERATOR"},
    {0x348C86BEu, "MOBILE RADAR"},
    {0x84083571u, "SECURE BLACK BOX"},
    {0x7997522Cu, "UPLOAD BLACK BOX DATA"},
    {0x86CFEEDBu, "SEAF ARTILLERY"},
    {0x4E193A93u, "SEIZE THE CIVILIAN SATELLITE TOWERS (Broken)"},
    {0xB469DB1Cu, "LAUNCH ICBM"},
    {0x47D16D95u, "RAISE FLAG OF SUPER EARTH"},
    {0x4C10B12Eu, "TERMINATE ILLEGAL BROADCAST"},
    {0xFDAB51C3u, "UPLOAD ESCAPE POD DATA"},
    {0x2F2DB98Du, "REINFORCEMENT PODS"},
    {0x5A7F68D0u, "SECURE TACTICAL VIDEO CAMERA"},
    {0x4D462AA3u, "EXTRACT WITH FOOTAGE"},
    {0xC458CD4Cu, "UPLOAD DATA VIA LOCAL RELAY"},
    {0x36F1FF26u, "DELIVER CARGO TO THE PICKUP POINT"},
    {0x37A8855Du, "RETRIEVE THE BLACK BOX"},
    {0xADDE9483u, "COLLECT BLACK BOX"},
    {0xCAB216B0u, "DESTROY ROGUE RESEARCH STATION"},
    {0x71E008F6u, "Investigate Rogue Research Station(Broken?)"},
    {0x347978AFu, "DESTROY HARD DRIVES"},
    {0x0291DD0Au, "ACTIVATE OIL PUMPS"},
    {0xFD5054DAu, "REACTIVATE POWER GENERATOR"},
    {0x514A4DF3u, "RESCUE SCIENCE TEAMS"},
    {0xBB622974u, "RETRIEVE LAUNCH CODES"},
    {0x6B7A6B8Au, "START FUEL PUMPS"},
    {0x8FECDCE5u, "COLLECT ENCRYPTED HARD DRIVE"},
    {0x1D34F7D6u, "DOCUMENT EVIDENCE"},
    {0x7AB516FDu, "TRANSFER OIL TO SHUTTLE"},
    {0xCD25868Fu, "CONDUCT MOBILE EXTRACTION"},
    {0x074530A0u, "SECURE GROUND ALL-TERRAIN EXTRACTION RIG"},
    {0x89D44533u, "ACQUIRE SOIL SCAN DATA"},
    {0x0EB04E4Au, "DEPLOY SEISMIC PROBE"},
    {0xD95501D5u, "ESTABLISH COMMUNICATION UPLINK"},
    {0x05359DA6u, "EVACUATE PRIORITY CITIZENS"},
    {0xF1969B14u, "LIDAR STATION"},
    {0xDE15642Cu, "COLLECT SAMPLES"},
    {0xE54877FAu, "EVACUATE HIGH-VALUE ASSETS"},
    {0x843D972Fu, "REPEL INVASION FLEET"},
    {0x7449E263u, "Tutorial Outpost"},
    {0x14E2CBCEu, "EARN YOUR HELLDIVER CAPE"},
    {0xC46443B2u, "SEAF SAM-SITE"},
    {0xD5CBD171u, "RETRIEVE ACCESS CODES"},
    {0x5B32E136u, "SEIZE FUSION BATTERIES"},
};

static const char* ObjectiveNameOf(uint32_t id)
{
    size_t i;
    for (i = 0; i < sizeof kObjectives / sizeof kObjectives[0]; i++)
    {
        if (kObjectives[i].id == id) return kObjectives[i].name;
    }
    return NULL;
}

// Operation id (mission row +0) -> operation name.
static const ObjectiveName kOperations[] = {
    // Automaton
    {0xC8859069u, "Launch ICBM"},
    {0x4E931A5Au, "Halt Cyborg Production"},
    {0xEAB60777u, "(Unknown Radar) (Corrupted)"},
    {0x19E3E290u, "Retrieve Valuable Data"},
    {0x6054942Fu, "Eliminate Automaton Hulks"},
    {0xFC3E2092u, "Sabotage Air Base"},
    {0xB891BC91u, "Seize Industrial Complex"},
    {0x6E079048u, "Eradicate Automaton Forces"},
    {0xDDD086E1u, "Rapid Acquisition"},
    {0xFC2C1985u, "(Anti-Air Emplacement)"},
    {0x6688D629u, "(Collect Samples)"},
    {0x114A27E3u, "(Destroy Fuel Reserves)"},
    {0xA41D64ACu, "Blitz: Search and Destroy"},
    {0x6A0E5E87u, "(Automaton Horde) (SUPER EARTH|Megafactory ONLY) (Corrupted)"},
    {0x9F772B40u, "Retrieve Essential Personnel"},
    {0x0BD14467u, "(Destroy Counter-Orbital Cannon) (Megafactory ONLY)"},
    {0x16BB6085u, "(Seaf SAM-Site) (Corrupted)"},
    {0x44F0B9ABu, "Evacuate High-Value Assets"},
    {0xE7950022u, "Evacuate High-Value Assets (City)"},
    {0x7F27FABBu, "(Destroy Fuel Reserves + Destroy Dropships)"},
    {0x28724DD6u, "(Destroy Stockpiled Ammunition)"},
    {0x78298D39u, "Destroy Command Bunkers"},
    {0xE7A328ACu, "Conduct Geological Survey"},
    {0x73813AEBu, "(Destroy Bio-Processors)"},
    {0x2EB0A566u, "Sabotage Supply Bases"},
    {0x4D2698EAu, "Eliminate Devastators"},
    {0x867A4377u, "Emergency Evacuation"},
    {0x2EF80B86u, "Neutralize Ground-To-Orbit Defenses"},
    {0xB1423C35u, "Spread Democracy"},
    {0x33324F6Au, "Start Fuel Pumps"},
    {0x59A1B9FDu, "Terminate Illegal Broadcast"},
    {0x2E33A362u, "Upload Escape Pod Data"},
    {0x41277C66u, "Sabotage Air Base"},
    {0x0EDF7DC1u, "Destroy Transmission Network"},
    {0xFBEDADBBu, "Eliminate Automaton Factory Strider"},
    {0x28657500u, "Blitz: Search and Destroy (City)"},
    {0x01C642ADu, "Sabotage Supply Bases (City)"},
    {0xFB17925Fu, "Sabotage Air Base (City)"},
    {0x8356C55Eu, "Destroy Command Bunkers (City)"},
    {0x8AE4B16Fu, "Eliminate Automaton Hulks (City)"},
    {0xF90D2192u, "Eradicate Automaton Forces (City)"},
    {0x66973339u, "Annex Untapped Mineral Sites"},
    {0x485A673Cu, "Confiscate Assets"},
    {0x2AE58458u, "Sabotage Orgo-Plasma Synthesis"},
    {0x892E1F56u, "Commando: Extract Intel"},
    {0x26DAEE26u, "Commando: Acquire Evidence"},
    {0x365C15A3u, "Commando: Secure Black Box"},
    {0x30D7BBE8u, "Commando: (Unknown) (Megafactory)"},
    {0xCB50DA5Au, "Commando: (Unknown) (Megafactory)"},
    {0x8B411340u, "Destroy Bio-Processors"},
    {0x88A2290Bu, "(Unknown) (Corrupted)"},
    {0x3BC712DAu, "Blitz: Search and Destroy (Megafactory)"},
    {0x2903BB78u, "Neutralize Ground-To-Orbit Defenses (Megafactory)"},
    {0xED2CA17Cu, "Sabotage Air Base (Megafactory)"},
    {0x2DEB91DAu, "Sabotage Supply Bases (Megafactory)"},
    {0x5DF979D4u, "Spread Democracy (Megafactory)"},
    {0x1D1C665Du, "Eradicate Automaton Forces (Megafactory)"},
    // Terminid
    {0x3742151Cu, "Retrieve Recon Craft Intel"},

    {0xF1A8DA3Fu, "Retrieve Recon Craft Intel"},
    {0x8EC2C315u, "Launch ICBM"},
    {0x8D997B78u, "(Unknown) (Corrupted)"},
    {0xF485F086u, "(Unknown Radar) (Corrupted)"},
    {0x5E794ECFu, "Eliminate Chargers"},
    {0xC4E5F4E1u, "Retrieve Valuable Data"},
    {0x23CDB47Au, "Enable Oil Extraction"},
    {0x11A97E22u, "Eradicate Terminid Swarm"},
    {0x8E5F365Du, "Purge Hatcheries"},
    {0xAD738E4Bu, "(Collect Samples)"},
    {0xB616AB38u, "Blitz: Search and Destroy (Colony)"},
    {0x05ECD4F2u, "Blitz: Secure Research Site"},
    {0x25F5D574u, "(Bug Horde) (SUPER EARTH|Megafactory ONLY) (Corrupted)"},
    {0xD328BD53u, "Retrieve Essential Personnel"},
    {0x81B2E179u, "Eliminate Bile Titans"},
    {0x0AE2FD36u, "(Retrieve Mutant Larva)"},
    {0xC341EEFAu, "Evacuate High-Value Assets"},
    {0xC52B8C58u, "(Activate Oil Pump)"},
    {0xAC017E1Du, "(Destroy Eggs)"},
    {0x31506322u, "(Tutorial) (Corrupted)"},
    {0xDBD6ADB4u, "(Investigate Rogue Research Station) (Corrupted)"},
    {0xF625A59Bu, "Nuke Nursery"},
    {0x8BBEF0A3u, "Nuke Nursery"},
    {0x9EFB40B4u, "Conduct Geological Survey"},
    {0x560FCAE7u, "Conduct Geological Survey"},
    {0x8A896A2Du, "Eliminate Brood Commanders"},
    {0x11670381u, "Emergency Evacuation"},
    {0x0CA9FFC6u, "Spread Democracy"},
    {0x18C5639Cu, "Start Fuel Pumps"},
    {0x026225D7u, "Activate Oil Pumps"},
    {0xAF1A006Du, "Terminate Illegal Broadcast"},
    {0xACAF25DFu, "Upload Escape Pod Data"},
    {0x317EF3EDu, "Activate Terminid Control System (Corrupted)"},
    {0xCCAC965Eu, "Activate TCS+ Station"},
    {0xB3252883u, "Deactivate Terminid Control System (Corrupted)"},
    {0xE6001407u, "Deploy Dark Fluid (Corrupted)"},
    {0xE31043D3u, "Eliminate Impaler"},
    {0x299FE025u, "Scour Surface"},
    {0x8F81B745u, "Cull Spawn"},
    {0xF6926105u, "Root Out Hives"},
    {0x55E02B97u, "Collect Meteorological Data"},
    {0x5ABC45D8u, "Extract Research Probe Data"},
    {0xE8F1B2A3u, "Collect Gloom-Infused Oil"},
    {0x70030D94u, "Chart Terminid Tunnels"},
    {0x71E28FB6u, "Collect Gloom Spore Readings"},
    {0x722C7BCEu, "Blitz: Search and Destroy (City)"},
    {0x3428204Cu, "Cleanse Infested District"},
    {0x0EFE627Du, "Restore Air Quality"},
    {0xC4CA81D6u, "(Activate Oil Pumps) (City) (Corrupted)"},
    {0xC6B117F0u, "Emergency Evacuation"},
    {0xC199D7A8u, "Purge Hatcheries"},
    {0x1DC6C529u, "Evacuate High-Value Assets (City)"},
    {0x39235FDAu, "Eradicate Terminid Swarm (City)"},
    {0xD2DB4045u, "Nuke Nursery (City)"},
    {0x354C0095u, "(Hive World Spire)"},
    {0x7AA1DA09u, "Restart Pumps (City)"},
    {0xD23BCB3Eu, "Extract E-711"},
    {0x04512EECu, "Destroy Spore Lung"},
    {0xBA24A27Bu, "Conduct Mobile E-711 Extraction"},

    // Illuminate
    {0xD3C7B49Eu, "(Unknown Radar) (Corrupted)"},
    {0x6E7FDB62u, "Retrieve Valuable Data"},
    {0x33C4A88Bu, "Launch ICBM"},
    {0x63A91BD9u, "(Eradicate Illuminate Invasion Fleet) (SUPER EARTH ONLY)"},
    {0x9762CB31u, "(Collect Samples)"},
    {0x55D4F6E4u, "Blitz: Destroy Illuminate Warp Ships"},
    {0xE46ACE86u, "Blitz: Destroy Warp Gateways"},
    {0x6CE7B57Cu, "(Illuminate Horde) (SUPER EARTH|Megafactory ONLY) (Corrupted)"},
    {0x937B735Fu, "Evacuate High-Value Assets"},
    {0x832B5684u, "(Destroy Illuminate Warp Ship)"},
    {0xA16670D7u, "(Launch ICBM)"},
    {0xD2FB7171u, "(Retrieve Essential Personnel)"},
    {0xD9D547BAu, "Conduct Geological Survey"},
    {0x4C0E8EB2u, "(Unknown) (Corrupted)"},
    {0xD55FDE24u, "(Unknown) (Corrupted)"},
    {0xD37E8405u, "Destroy Harvesters"},
    {0xCB1A023Fu, "(Unknown) (Corrupted)"},
    {0xC3D63B66u, "Free Colony"},
    {0x5F3C51F2u, "Spread Democracy"},
    {0x9DE370F0u, "Retrieve Recon Craft Intel"},
    {0x890DA150u, "Evacuate Colonists"},
    {0x53662755u, "Terminate Illegal Broadcast"},
    {0x82C43222u, "Free The City"},
    {0x6C158DB9u, "Blitz: Destroy Illuminate Warp Ships (City)"},
    {0x51B28BA1u, "Destroy Harvesters (City)"},
    {0xBDE71789u, "Evacuate Citizens"},
    {0x1BC57256u, "Evacuate High-Value Assets"},
    {0x5100F5BAu, "Repel Invasion Fleet"},
    {0x21DA3BDBu, "(Eradicate Illuminate Invasion Fleet) (SUPER EARTH ONLY)"},
    {0x4C18E213u, "Retrieve Recon Craft Intel (City)"},
    {0x4362DE58u, "Take Down Overship"},
    {0x0B03BF02u, "Take Down Overship (City)"},
    {0x80294928u, "(Confiscate Assets)"},
    {0x67612419u, "(Destroy all facility buildings)"},
    {0x5B633EA7u, "Neutralize Anomalous Artifacts"},
    {0x30A185C9u, "Destroy Exospire"},
    {0x2ADE118Au, "Infiltrate Illuminate Lair"},
    {0x2B6FC5D7u, "Extract Anomalous Material"},
    {0x76686034u, "Destroy Gazer Spire"},
    {0x2FF73A9Eu, "Blitz: Suppress Toxic Pollination"},
    {0x9CB31C68u, "Conduct Geological Survey"},
    {0xAFEBD19Du, "Retrieve Valuable Data"},
    {0xA227155Du, "Democratize the Void"},
    {0xF78B8622u, "Infiltrate Illuminate Lair"},
    {0x9DB8C2A7u, "Take Down Overship (Void)"},
};

static const char* OperationNameOf(uint32_t id)
{
    size_t i;
    for (i = 0; i < sizeof kOperations / sizeof kOperations[0]; i++)
    {
        if (kOperations[i].id == id) return kOperations[i].name;
    }
    return NULL;
}

static const HfApi* g_api;
static HfMod* g_mod;

static GenSite g_gens[GEN_COUNT];

static volatile LONG g_ship;

static volatile LONG g_reroll_request; // set by panel thread, executed on game thread

static volatile LONG g_status_kind;
static volatile LONG64 g_status_until;
static volatile LONG g_rerolls;

static int g_screen;

static uintptr_t g_game_base;
static MissionRow g_rows[MISSION_ROWS];
static int g_rows_ready;
static uint32_t g_rng = 1;

static HfFn_UpdateMissionCardDuration g_card_original;
static CardInfo g_card;
static volatile LONG g_card_valid;
static volatile LONG g_card_lock;
static volatile LONG g_pred_open;

static HfFn_SelectObjectives g_select_original;

typedef struct CompProfile
{
    int used;
    uint32_t kind;
    int main_v;
    int side_v;
    int specify;
    CompItem main_items[COMP_ITEM_MAX];
    int main_item_count;
    CompItem side_items[COMP_ITEM_MAX];
    int side_item_count;
    uint8_t step_custom[COMP_MAIN_ITEM_MAX];
    uint8_t step_n[COMP_MAIN_ITEM_MAX];
    uint32_t step_ids[COMP_MAIN_ITEM_MAX][COMP_STEP_MAX];
    uint8_t step_cnt[COMP_MAIN_ITEM_MAX][COMP_STEP_MAX];
} CompProfile;

static volatile LONG g_comp_drop;
static volatile LONG g_comp_applied;
static volatile LONG g_comp_lock;
static volatile LONG g_comp_pick; // picker: 0 none, kind * 16 + index + 1
static volatile LONG g_comp_scroll;
static volatile LONG g_tab;
static CompProfile g_profiles[COMP_PROFILE_MAX];
static volatile LONG g_active_kind;
static volatile LONG g_comp_step_pick;
static volatile LONG g_comp_prepick;

static LONG64 Now(void) { return (LONG64)GetTickCount64(); }

static uint32_t RngNext(void)
{
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return x;
}

static int ReadMem(uintptr_t at, void* out, size_t n)
{
    SIZE_T got = 0;
    if (at == 0 || out == NULL || n == 0) return 0;
    return ReadProcessMemory(GetCurrentProcess(), (const void*)at, out, n, &got) && got == n;
}

static int WriteMem(uintptr_t at, const void* in, size_t n)
{
    SIZE_T wrote = 0;
    if (at == 0 || in == NULL || n == 0) return 0;
    return WriteProcessMemory(GetCurrentProcess(), (void*)at, in, n, &wrote) && wrote == n;
}

static int LoadMissionRows(void)
{
    size_t size = 0;
    int i;
    int valid = 0;
    uint8_t raw[MISSION_ROW_READ];

    if (g_rows_ready) return 1;

    if (g_game_base == 0)
    {
        g_game_base = g_api->module_base("game.dll", &size);
        if (g_game_base == 0 || size == 0)
        {
            g_api->log(g_mod, "找不到 game.dll，无法改写任务列表");
            return 0;
        }
    }

    for (i = 0; i < (int)MISSION_ROWS; i++)
    {
        uintptr_t at = g_game_base + MISSION_TABLE_RVA + (uintptr_t)i * MISSION_ROW_SIZE;
        MissionRow* row = &g_rows[i];
        if (!ReadMem(at, raw, sizeof raw)) return 0;

        memcpy(&row->id, raw + 0x00, 4);
        row->enabled = raw[0x04];
        memcpy(&row->faction, raw + 0x08, 4);
        memcpy(&row->low, raw + 0x0C, 4);
        memcpy(&row->high, raw + 0x10, 4);
        row->kind = raw[0x34];
        memcpy(&row->delta, raw + 0x360, 4);

        if (row->id != 0 && row->enabled <= 1 && row->low >= 1 && row->high >= row->low && row->high <= 11) valid++;
    }

    if (valid < 100)
    {
        g_api->log(g_mod, "任务行表校验失败（%d/162 行合法），可能是游戏版本不匹配", valid);
        return 0;
    }

    g_rows_ready = 1;
    g_api->log(g_mod, "任务行表已读取：%d 行合法", valid);
    return 1;
}

static const MissionRow* FindRow(uint32_t id)
{
    int i;
    for (i = 0; i < (int)MISSION_ROWS; i++)
    {
        if (g_rows[i].id == id) return &g_rows[i];
    }
    return NULL;
}

static void LockCards(void)
{
    while (InterlockedExchange(&g_card_lock, 1) != 0) Sleep(0);
}

static void UnlockCards(void) { InterlockedExchange(&g_card_lock, 0); }

static void LockComp(void)
{
    while (InterlockedExchange(&g_comp_lock, 1) != 0) Sleep(0);
}

static void UnlockComp(void) { InterlockedExchange(&g_comp_lock, 0); }

static CompProfile* ProfileByKind(int kind)
{
    CompProfile* p;

    if (kind < 0 || kind >= COMP_PROFILE_MAX) return NULL;
    p = &g_profiles[kind];
    if (!p->used)
    {
        memset(p, 0, sizeof *p);
        p->used = 1;
        p->kind = (uint32_t)kind;
        p->main_v = COMP_OFF;
        p->side_v = COMP_OFF;
    }
    return p;
}

static int ReadMissionName(uint32_t row, char* out, size_t cap)
{
    uintptr_t row_at;
    uintptr_t text = 0;
    char buf[CARD_NAME_MAX];
    size_t i;

    if (out == NULL || cap < 2) return 0;
    out[0] = '\0';
    if (g_game_base == 0 || row >= MISSION_ROWS) return 0;

    row_at = g_game_base + MISSION_TABLE_RVA + (uintptr_t)row * MISSION_ROW_SIZE;
    if (!ReadMem(row_at + MISSION_ROW_NAME, &text, sizeof text) || text == 0) return 0;
    if (!ReadMem(text, buf, sizeof buf - 1)) return 0;
    buf[sizeof buf - 1] = '\0';

    for (i = 0; buf[i] != '\0'; i++)
    {
        unsigned char c = (unsigned char)buf[i];
        if (c < 0x20 || c == 0x7F) return 0;
    }
    if (i < 2) return 0;
    if (i >= cap) i = cap - 1;
    memcpy(out, buf, i);
    out[i] = '\0';
    return 1;
}

static void CaptureCard(void* card, const uint8_t* mission)
{
    uint8_t head[0x1C];
    uint8_t entries[MISSION_ENTRY_COUNT * MISSION_ENTRY_SIZE];
    uint16_t row16 = 0;
    uint32_t level, row, id = 0;
    char name[CARD_NAME_MAX];
    uintptr_t row_at;
    CardInfo info;
    CardInfo prev;
    int reuse = 0;
    int i, changed;

    if (card == NULL || mission == NULL) return;
    if (!ReadMem((uintptr_t)mission, head, sizeof head)) return;

    level = head[9];
    memcpy(&row16, head + 0x1A, 2);
    row = row16;
    if (level == 0 || level > 11 || row >= MISSION_ROWS) return;

    LoadMissionRows();

    LockCards();
    if (g_card_valid && g_card.card == card && g_card.row == row && g_card.level == level && g_card.f_main_count > 0)
    {
        prev = g_card;
        reuse = 1;
    }
    UnlockCards();

    if (g_rows_ready) id = g_rows[row].id;
    if (!ReadMissionName(row, name, sizeof name)) name[0] = '\0';

    memset(&info, 0, sizeof info);
    info.card = card;
    info.row = row;
    info.level = level;
    info.id = id;
    memcpy(info.name, name, sizeof info.name);
    info.name[CARD_NAME_MAX - 1] = '\0';

    row_at = g_game_base + MISSION_TABLE_RVA + (uintptr_t)row * MISSION_ROW_SIZE;
    if (g_game_base != 0 && ReadMem(row_at + MISSION_ROW_ENTRIES, entries, sizeof entries))
    {
        for (i = 0; i < (int)MISSION_ENTRY_COUNT; i++)
        {
            const uint8_t* e = entries + i * MISSION_ENTRY_SIZE;
            uint32_t oid, cls;

            memcpy(&oid, e, 4);
            memcpy(&cls, e + 0xC, 4);
            if (oid == 0) continue;
            if (cls == OBJECTIVE_CLASS_MAIN)
            {
                info.main_total++;
                if (info.main_count < CARD_MAIN_MAX) info.main_ids[info.main_count++] = oid;
            }
            else if (cls == OBJECTIVE_CLASS_OPTIONAL)
            {
                info.side_total++;
                if (info.side_count < CARD_SIDE_MAX) info.side_ids[info.side_count++] = oid;
            }
        }
    }

    if (reuse)
    {
        info.f_main_count = prev.f_main_count;
        memcpy(info.f_main_ids, prev.f_main_ids, sizeof info.f_main_ids);
        memcpy(info.f_main_rows, prev.f_main_rows, sizeof info.f_main_rows);
        memcpy(info.f_main_steps, prev.f_main_steps, sizeof info.f_main_steps);
        memcpy(info.f_main_step_ids, prev.f_main_step_ids, sizeof info.f_main_step_ids);
    }
    else if (g_game_base != 0 && g_rows_ready)
    {
        uint32_t fac = g_rows[row].faction;
        uint8_t kd = g_rows[row].kind;
        int r;

        for (r = 0; r < (int)MISSION_ROWS && info.f_main_count < F_MAIN_MAX; r++)
        {
            uint8_t ent[MISSION_ENTRY_COUNT * MISSION_ENTRY_SIZE];
            uintptr_t at;
            int steps = 0, k, d;
            uint32_t sids[COMP_STEP_MAX];

            if (g_rows[r].id == 0 || g_rows[r].enabled == 0 || g_rows[r].faction != fac || g_rows[r].kind != kd)
                continue;
            at = g_game_base + MISSION_TABLE_RVA + (uintptr_t)r * MISSION_ROW_SIZE + MISSION_ROW_ENTRIES;
            if (!ReadMem(at, ent, sizeof ent)) continue;

            for (k = 0; k < (int)MISSION_ENTRY_COUNT; k++)
            {
                uint32_t oid, cls;
                memcpy(&oid, ent + k * MISSION_ENTRY_SIZE, 4);
                memcpy(&cls, ent + k * MISSION_ENTRY_SIZE + 0xC, 4);
                if (oid == 0 || cls != 1) continue;
                if (steps < COMP_STEP_MAX) sids[steps] = oid;
                steps++;
            }
            for (k = 0; k < (int)MISSION_ENTRY_COUNT && info.f_main_count < F_MAIN_MAX; k++)
            {
                uint32_t oid, cls;

                memcpy(&oid, ent + k * MISSION_ENTRY_SIZE, 4);
                memcpy(&cls, ent + k * MISSION_ENTRY_SIZE + 0xC, 4);
                if (oid == 0 || cls != OBJECTIVE_CLASS_MAIN) continue;

                for (d = 0; d < info.f_main_count; d++)
                    if (info.f_main_ids[d] == oid) break;
                if (d < info.f_main_count) continue;

                info.f_main_ids[info.f_main_count] = oid;
                info.f_main_rows[info.f_main_count] = (uint32_t)r;
                info.f_main_steps[info.f_main_count] = (uint8_t)(steps > 255 ? 255 : steps);
                for (d = 0; d < COMP_STEP_MAX; d++)
                    info.f_main_step_ids[info.f_main_count][d] = d < steps ? sids[d] : 0;
                info.f_main_count++;
            }
        }
    }

    LockCards();
    changed = (g_card_valid == 0 || g_card.card != card || g_card.row != row || g_card.level != level);
    g_card = info;
    InterlockedExchange(&g_card_valid, 1);
    UnlockCards();

    if (g_rows_ready) InterlockedExchange(&g_active_kind, (LONG)g_rows[row].kind);

    if (changed)
    {
        if (name[0] != '\0')
            g_api->log(g_mod, "当前任务：难度 %u，任务 %u「%s」（主线 %d 条，支线 %d 条）", level, id, name,
                       info.main_count, info.side_count);
        else
            g_api->log(g_mod, "当前任务：难度 %u，任务行 %u（名称读取失败；主线 %d 条，支线 %d 条）", level, row,
                       info.main_count, info.side_count);
    }
}

static void DetourCardDuration(void* card, uint64_t unused, const uint8_t* mission)
{
    CaptureCard(card, mission);
    if (g_card_original != NULL) g_card_original(card, unused, mission);
}

static int EntryClassOf(const uint8_t* entries, uint32_t id)
{
    int i;
    for (i = 0; i < (int)MISSION_ENTRY_COUNT; i++)
    {
        uint32_t oid, cls;
        memcpy(&oid, entries + i * MISSION_ENTRY_SIZE, 4);
        if (oid != id) continue;
        memcpy(&cls, entries + i * MISSION_ENTRY_SIZE + 0xC, 4);
        return (int)cls;
    }
    return -1;
}

// Rebuild the selected objective list from the active profile (counts or explicit targets).
static void ApplyComposition(uint8_t* inputs, uint32_t* ids, uint32_t* classes, uint32_t* count)
{
    uint8_t entries[MISSION_ENTRY_COUNT * MISSION_ENTRY_SIZE];
    uint32_t out_ids[32];
    int32_t out_cls[32];
    uint32_t row, n, m = 0, i;
    int want_main, want_side;
    int main_kept = 0, side_kept = 0;
    int k, j, dup;
    int specify;
    CompItem spec_main[COMP_ITEM_MAX], spec_side[COMP_ITEM_MAX];
    int spec_main_n = 0, spec_side_n = 0;
    int spec_total = 0, spec_applied = 0;
    CardInfo card;
    int have_card = 0;
    CompProfile* prof = NULL;

    uint8_t step_custom[COMP_ITEM_MAX];
    uint8_t step_n_snap[COMP_ITEM_MAX];
    uint32_t step_ids_snap[COMP_ITEM_MAX][COMP_STEP_MAX];
    uint8_t step_cnt_snap[COMP_ITEM_MAX][COMP_STEP_MAX];

    if (inputs == NULL || ids == NULL || count == NULL) return;
    n = *count;
    if (n == 0 || n > 32) return;

    if (!g_ship) return; // only act on the ship
    if (!LoadMissionRows()) return;

    memcpy(&row, inputs + 8, 4);
    if (row >= MISSION_ROWS) return;

    LockComp();
    prof = ProfileByKind((int)g_rows[row].kind);
    specify = 0;
    want_main = COMP_OFF;
    want_side = COMP_OFF;
    memset(step_custom, 0, sizeof step_custom);
    memset(step_n_snap, 0, sizeof step_n_snap);
    memset(step_ids_snap, 0, sizeof step_ids_snap);
    memset(step_cnt_snap, 0, sizeof step_cnt_snap);
    if (prof != NULL)
    {
        specify = prof->specify;
        spec_main_n = prof->main_item_count;
        spec_side_n = prof->side_item_count;
        if (spec_main_n < 0) spec_main_n = 0;
        if (spec_main_n > COMP_ITEM_MAX) spec_main_n = COMP_ITEM_MAX;
        if (spec_side_n < 0) spec_side_n = 0;
        if (spec_side_n > COMP_ITEM_MAX) spec_side_n = COMP_ITEM_MAX;
        for (i = 0; i < (uint32_t)spec_main_n; i++) spec_main[i] = prof->main_items[i];
        for (i = 0; i < (uint32_t)spec_side_n; i++) spec_side[i] = prof->side_items[i];
        for (i = 0; i < COMP_MAIN_ITEM_MAX; i++)
        {
            step_custom[i] = prof->step_custom[i];
            step_n_snap[i] = prof->step_n[i];
            memcpy(step_ids_snap[i], prof->step_ids[i], sizeof step_ids_snap[i]);
            memcpy(step_cnt_snap[i], prof->step_cnt[i], sizeof step_cnt_snap[i]);
        }
        want_main = prof->main_v;
        want_side = prof->side_v;
    }
    UnlockComp();

    if (specify)
    {
        for (i = 0; i < (uint32_t)spec_main_n; i++)
            if (spec_main[i].id != 0 && spec_main[i].count > 0) spec_total += spec_main[i].count;
        for (i = 0; i < (uint32_t)spec_side_n; i++)
            if (spec_side[i].id != 0 && spec_side[i].count > 0) spec_total += spec_side[i].count;
    }
    if (spec_total == 0) specify = 0;

    if (!specify && want_main <= COMP_OFF && want_side <= COMP_OFF) return;

    if (!ReadMem(g_game_base + MISSION_TABLE_RVA + (uintptr_t)row * MISSION_ROW_SIZE + MISSION_ROW_ENTRIES, entries,
                 sizeof entries))
        return;

    if (specify)
    {
        LockCards();
        if (g_card_valid)
        {
            card = g_card;
            have_card = 1;
        }
        UnlockCards();
    }

    if (specify)
    {

        {
            uint32_t step_ids[32];
            int step_cls[32];
            int step_n = 0;

            for (i = 0; i < (uint32_t)spec_main_n; i++)
            {
                uint8_t src_entries[MISSION_ENTRY_COUNT * MISSION_ENTRY_SIZE];
                uint32_t src_row = row;
                const uint8_t* src = entries;
                int c, cls, found = 0, k2, d;

                if (spec_main[i].id == 0 || spec_main[i].count <= 0) continue;

                if (have_card)
                {
                    for (k2 = 0; k2 < card.f_main_count; k2++)
                    {
                        if (card.f_main_ids[k2] != spec_main[i].id) continue;
                        src_row = card.f_main_rows[k2];
                        found = 1;
                        break;
                    }
                }
                if (!found && EntryClassOf(entries, spec_main[i].id) == (int)OBJECTIVE_CLASS_MAIN)
                {
                    src_row = row;
                    found = 1;
                }
                if (!found) continue;

                if (src_row != row)
                {
                    if (!ReadMem(g_game_base + MISSION_TABLE_RVA + (uintptr_t)src_row * MISSION_ROW_SIZE +
                                     MISSION_ROW_ENTRIES,
                                 src_entries, sizeof src_entries))
                        continue;
                    src = src_entries;
                }

                cls = EntryClassOf(src, spec_main[i].id);
                if (cls != (int)OBJECTIVE_CLASS_MAIN) continue;

                for (c = 0; c < spec_main[i].count && m < 32; c++)
                {
                    out_ids[m] = spec_main[i].id;
                    out_cls[m] = (int32_t)cls;
                    m++;
                    main_kept++;
                    spec_applied++;
                }

                if (i < COMP_ITEM_MAX && step_custom[i])
                {

                    int si;
                    for (si = 0; si < (int)step_n_snap[i] && step_n < 32; si++)
                    {
                        uint32_t oid = step_ids_snap[i][si];
                        int rep, cnt;

                        if (oid == 0) continue;
                        if (EntryClassOf(src, oid) != 1) continue;
                        for (d = 0; d < step_n; d++)
                            if (step_ids[d] == oid) break;
                        if (d < step_n) continue;
                        cnt = (int)step_cnt_snap[i][si];
                        if (cnt <= 0) continue;
                        if (cnt > 32) cnt = 32;
                        for (rep = 0; rep < cnt && step_n < 32; rep++)
                        {
                            step_ids[step_n] = oid;
                            step_cls[step_n] = 1;
                            step_n++;
                        }
                    }
                }
                else
                {

                    for (k2 = 0; k2 < (int)MISSION_ENTRY_COUNT && step_n < 32; k2++)
                    {
                        uint32_t oid, ecls;

                        memcpy(&oid, src + k2 * MISSION_ENTRY_SIZE, 4);
                        memcpy(&ecls, src + k2 * MISSION_ENTRY_SIZE + 0xC, 4);
                        if (oid == 0 || ecls != 1) continue;
                        for (d = 0; d < step_n; d++)
                            if (step_ids[d] == oid) break;
                        if (d < step_n) continue;
                        step_cls[step_n] = 1;
                        step_ids[step_n++] = oid;
                    }
                }
            }

            if (main_kept > 0)
            {
                int k2;
                for (k2 = 0; k2 < step_n && m < 32; k2++)
                {
                    out_ids[m] = step_ids[k2];
                    out_cls[m] = step_cls[k2];
                    m++;
                }
            }
            else
            {

                for (i = 0; i < n && m < 32; i++)
                {
                    int cls = classes != NULL ? (int)classes[i] : EntryClassOf(entries, ids[i]);
                    if (cls == (int)OBJECTIVE_CLASS_MAIN || cls == (int)OBJECTIVE_CLASS_OPTIONAL) continue;
                    out_ids[m] = ids[i];
                    out_cls[m] = cls;
                    m++;
                }
            }
        }

        for (i = 0; i < (uint32_t)spec_side_n && m < 32; i++)
        {
            int c;
            if (spec_side[i].id == 0 || spec_side[i].count <= 0) continue;
            if (EntryClassOf(entries, spec_side[i].id) != (int)OBJECTIVE_CLASS_OPTIONAL) continue;
            for (c = 0; c < spec_side[i].count && m < 32; c++)
            {
                out_ids[m] = spec_side[i].id;
                out_cls[m] = (int32_t)OBJECTIVE_CLASS_OPTIONAL;
                m++;
                side_kept++;
                spec_applied++;
            }
        }

        if (spec_applied == 0) return; // no specified target belongs to this row: do not interfere
    }
    else
    {

        int mandatory = 0;
        for (i = 0; i < n; i++)
        {
            int cls = classes != NULL ? (int)classes[i] : EntryClassOf(entries, ids[i]);
            if (cls == (int)OBJECTIVE_CLASS_MAIN)
            {
                if (want_main >= 0 && main_kept >= want_main) continue;
                main_kept++;
            }
            else if (cls == (int)OBJECTIVE_CLASS_OPTIONAL)
            {
                if (want_side >= 0 && side_kept >= want_side) continue;
                side_kept++;
            }
            if (cls == (int)OBJECTIVE_CLASS_MAIN || cls == 1) mandatory++;
            out_ids[m] = ids[i];
            out_cls[m] = cls;
            m++;
        }

        for (k = 0; k < (int)MISSION_ENTRY_COUNT && m < 32; k++)
        {
            uint32_t oid, cls;
            float weight;
            memcpy(&oid, entries + k * MISSION_ENTRY_SIZE, 4);
            memcpy(&weight, entries + k * MISSION_ENTRY_SIZE + 4, 4);
            memcpy(&cls, entries + k * MISSION_ENTRY_SIZE + 0xC, 4);
            if (oid == 0 || !(weight > 0.0f)) continue;
            if (cls == OBJECTIVE_CLASS_MAIN)
            {
                if (want_main < 0 || main_kept >= want_main || mandatory >= COMP_HUD_MAX) continue;
            }
            else if (cls == OBJECTIVE_CLASS_OPTIONAL)
            {
                if (want_side < 0 || side_kept >= want_side) continue;
            }
            else
            {
                continue;
            }
            dup = 0;
            for (j = 0; j < (int)m; j++)
                if (out_ids[j] == oid) dup = 1;
            if (dup) continue;
            out_ids[m] = oid;
            out_cls[m] = (int32_t)cls;
            m++;
            if (cls == OBJECTIVE_CLASS_MAIN)
            {
                main_kept++;
                mandatory++;
            }
            else
            {
                side_kept++;
            }
        }

        // Pad from this row's own entries; duplicates are allowed when the row is short.
        if (want_main >= 0 && main_kept < want_main)
        {
            for (k = 0; k < (int)MISSION_ENTRY_COUNT * 16 && main_kept < want_main && m < 32 && mandatory < COMP_HUD_MAX; k++)
            {
                uint32_t oid, cls;
                float weight;
                int idx = k % (int)MISSION_ENTRY_COUNT;

                memcpy(&oid, entries + idx * MISSION_ENTRY_SIZE, 4);
                memcpy(&weight, entries + idx * MISSION_ENTRY_SIZE + 4, 4);
                memcpy(&cls, entries + idx * MISSION_ENTRY_SIZE + 0xC, 4);
                if (oid == 0 || !(weight > 0.0f) || cls != OBJECTIVE_CLASS_MAIN) continue;
                out_ids[m] = oid;
                out_cls[m] = (int32_t)cls;
                m++;
                main_kept++;
                mandatory++;
            }
        }
        if (want_side >= 0 && side_kept < want_side)
        {
            for (k = 0; k < (int)MISSION_ENTRY_COUNT * 16 && side_kept < want_side && m < 32; k++)
            {
                uint32_t oid, cls;
                float weight;
                int idx = k % (int)MISSION_ENTRY_COUNT;

                memcpy(&oid, entries + idx * MISSION_ENTRY_SIZE, 4);
                memcpy(&weight, entries + idx * MISSION_ENTRY_SIZE + 4, 4);
                memcpy(&cls, entries + idx * MISSION_ENTRY_SIZE + 0xC, 4);
                if (oid == 0 || !(weight > 0.0f) || cls != OBJECTIVE_CLASS_OPTIONAL) continue;
                out_ids[m] = oid;
                out_cls[m] = (int32_t)cls;
                m++;
                side_kept++;
            }
        }
    }

    for (i = 0; i < m; i++)
    {
        ids[i] = out_ids[i];
        if (classes != NULL) classes[i] = (uint32_t)out_cls[i];
    }
    *count = m;

    {
        LONG applied = (LONG)((((int)g_rows[row].kind & 0xFF) << 16) | (main_kept << 8) | (side_kept & 0xFF));
        if (InterlockedExchange(&g_comp_applied, applied) != applied)
        {
            if (specify)
                g_api->log(g_mod, "任务构成已应用（指定内容）：主线 %d 条、支线 %d 条（原选择 %u 个目标）", main_kept,
                           side_kept, n);
            else
                g_api->log(g_mod, "任务构成已应用：主线 %d 条、支线 %d 条（原选择 %u 个目标）", main_kept, side_kept, n);
        }
    }
}

// Run the game's own selection, then trim or pad it per the panel profile.
static uint32_t DetourSelectObjectives(uint8_t* inputs, uint32_t* ids, uint32_t* classes)
{
    uint32_t n = g_select_original(inputs, ids, classes);
    ApplyComposition(inputs, ids, classes, &n);
    return n;
}

static uint32_t PickReplacement(const MissionRow* orig)
{
    uint32_t pick = 0;
    uint32_t picks = 0;
    int i;

    for (i = 0; i < (int)MISSION_ROWS; i++)
    {
        const MissionRow* m = &g_rows[i];
        if (m->id == 0 || m->enabled == 0 || m->id == orig->id) continue;
        if (m->kind != orig->kind || m->faction != orig->faction) continue;
        if (m->low != orig->low || m->high != orig->high) continue;
        if (m->delta != orig->delta) continue;
        picks++;
        if ((RngNext() % picks) == 0) pick = m->id;
    }
    return pick;
}

// Rewrite each operation's mission list; returns the number of rows changed.
static int RerollMissionOffers(void)
{
    int changed = 0;
    int o, i;

    if (!LoadMissionRows()) return 0;

    for (o = 0; o < (int)OP_ROWS; o++)
    {
        uintptr_t at = g_game_base + OP_TABLE_RVA + (uintptr_t)o * OP_ROW_SIZE;
        uint32_t range[2];
        uint8_t list[OP_LIST_MAX * 8];
        int used = 0;
        int touched = 0;

        if (!ReadMem(at + 0xC, range, sizeof range)) continue;
        if (range[0] < 1 || range[1] < range[0] || range[1] > 11) continue;
        if (!ReadMem(at + OP_LIST_OFF, list, sizeof list)) continue;

        while (used < (int)OP_LIST_MAX)
        {
            uint32_t id;
            memcpy(&id, list + used * 8, 4);
            if (id == 0) break;
            used++;
        }

        for (i = 0; i < used; i++)
        {
            uint32_t id;
            float weight;
            const MissionRow* orig;
            uint32_t pick;

            memcpy(&id, list + i * 8, 4);
            memcpy(&weight, list + i * 8 + 4, 4);
            if (id == 0) continue;
            if (weight > 1.0e6f) continue; // keep special high-weight missions

            orig = FindRow(id);
            if (orig == NULL || orig->kind != MISSION_KIND_STANDARD) continue;

            pick = PickReplacement(orig);
            if (pick == 0 || pick == id) continue;
            memcpy(list + i * 8, &pick, 4);
            touched++;
        }

        if (touched > 0)
        {
            if (WriteMem(at + OP_LIST_OFF, list, (size_t)used * 8))
            {
                changed++;
            }
            else
            {
                g_api->log(g_mod, "行动行 %d 的任务列表写入失败", o);
            }
        }
    }

    return changed;
}

static void RecordGen(int kind, void* a, void* b, void* c, LONG64 tick)
{
    GenSite* g = &g_gens[kind];
    g->a = (uintptr_t)a;
    g->b = (uintptr_t)b;
    g->c = (uintptr_t)c;
    InterlockedExchange64(&g->tick, tick);

    LONG n = InterlockedIncrement(&g->calls);
    if (n <= 3) g_api->log(g_mod, "%s: 第 %ld 次调用，参数 %p %p %p", g->name, n, a, b, c);
}

static void DetourGen(int kind, void* a, void* b, void* c)
{
    GenSite* g = &g_gens[kind];
    MissionGenFn original = g->original;
    LONG64 tick = Now();

    if (original != NULL) original(a, b, c);

    RecordGen(kind, a, b, c, tick);
}

static void DetourRegion(void* a, void* b, void* c) { DetourGen(0, a, b, c); }
static void DetourCampaign(void* a, void* b, void* c) { DetourGen(1, a, b, c); }
static void DetourDefence(void* a, void* b, void* c) { DetourGen(2, a, b, c); }

static void InstallHook(const char* what, uintptr_t target, void* detour, void** original)
{
    if (target == 0)
    {
        g_api->log(g_mod, "%s: 不可用（映射失败或游戏版本不匹配）", what);
        return;
    }
    if (g_api->hook(g_mod, target, detour, original) != 0)
        g_api->log(g_mod, "%s: 挂钩失败", what);
    else
        g_api->log(g_mod, "%s: 已挂钩", what);
}

static void InstallHooks(HfMod* mod)
{
    InstallHook("GenerateRegionMissions", (uintptr_t)hf_fn_GenerateRegionMissions(mod), (void*)DetourRegion,
                (void**)&g_gens[0].original);
    InstallHook("GenerateCampaignPlanetMissions", (uintptr_t)hf_fn_GenerateCampaignPlanetMissions(mod), (void*)DetourCampaign,
                (void**)&g_gens[1].original);
    InstallHook("GenerateDefencePlanetMissions", (uintptr_t)hf_fn_GenerateDefencePlanetMissions(mod), (void*)DetourDefence,
                (void**)&g_gens[2].original);

    if (hf_hook_UpdateMissionCardDuration(mod, DetourCardDuration, &g_card_original, 0) != 0)
        g_api->log(g_mod, "UpdateMissionCardDuration: 挂钩失败，面板无法列举任务");
    else
        g_api->log(g_mod, "UpdateMissionCardDuration: 已挂钩（面板可列举任务）");

    InstallHook("SelectObjectives", (uintptr_t)hf_fn_SelectObjectives(mod), (void*)DetourSelectObjectives,
                (void**)&g_select_original);
}

static void GameLoaded(HfMod* mod, HfEvent event, void* user)
{
    (void)event;
    (void)user;

    InstallHooks(mod);
    g_api->log(g_mod, "任务刷新就绪：打开星球任务列表后短按 M，面板会列出任务并随机替换");
}

static int ReplayGeneration(void)
{
    LONG64 now = Now();
    int order[GEN_COUNT];
    int count = 0;
    int replayed = 0;
    int i, j;

    for (i = 0; i < GEN_COUNT; i++)
    {
        LONG64 t = g_gens[i].tick;
        if (t != 0 && now - t <= (LONG64)GEN_MAX_AGE_MS) order[count++] = i;
    }

    for (i = 1; i < count; i++)
    {
        int key = order[i];
        LONG64 keyTick = g_gens[key].tick;
        for (j = i - 1; j >= 0 && g_gens[order[j]].tick > keyTick; j--) order[j + 1] = order[j];
        order[j + 1] = key;
    }

    for (i = 0; i < count; i++)
    {
        GenSite* g = &g_gens[order[i]];
        if (g->original == NULL) continue;
        g->original((void*)g->a, (void*)g->b, (void*)g->c);
        replayed++;
    }

    if (replayed > 0)
    {
        for (i = 0; i < count; i++) InterlockedExchange64(&g_gens[order[i]].tick, Now());
    }
    return replayed;
}

static void SetStatus(int kind)
{
    InterlockedExchange(&g_status_kind, kind);
    InterlockedExchange64(&g_status_until, Now() + (LONG64)STATUS_SHOW_MS);
}

static void Reroll(HfMod* mod)
{
    int changed, replayed;

    if (!g_ship)
    {
        SetStatus(STATUS_OFF_SHIP);
        return;
    }

    changed = RerollMissionOffers();
    if (changed == 0)
    {
        SetStatus(STATUS_FAILED);
        g_api->log(mod, "面板按钮：没有改写任何行动的任务列表（数据表不可用）");
        return;
    }

    replayed = ReplayGeneration();
    InterlockedIncrement(&g_rerolls);

    if (replayed > 0)
    {
        SetStatus(STATUS_REROLLED);
        g_api->log(mod, "面板按钮：改写 %d 个行动的任务列表，并重放 %d 个任务生成函数", changed, replayed);
    }
    else
    {
        SetStatus(STATUS_REROLLED_REOPEN);
        g_api->log(mod, "面板按钮：改写 %d 个行动的任务列表；尚无生成记录，重新打开星球即可看到新任务", changed);
    }
}

static void Tick(HfMod* mod, float dt, void* user)
{
    uint32_t state;

    (void)dt;
    (void)user;

    state = g_api->game_state(mod);
    InterlockedExchange(&g_ship, (state == HF_STATE_SHIP || state == HF_STATE_PREPARE_SHIP) ? 1 : 0);

    if (InterlockedExchange(&g_reroll_request, 0) != 0) Reroll(mod);
}

static const char* StatusLine(void)
{
    LONG64 now = Now();
    LONG k = g_status_kind;
    if (now <= g_status_until)
    {
        if (k == STATUS_WORKING) return "REROLLING...";
        if (k == STATUS_REROLLED) return "MISSIONS REROLLED";
        if (k == STATUS_REROLLED_REOPEN) return "REROLLED - REOPEN THE PLANET";
        if (k == STATUS_FAILED) return "REROLL FAILED (MISSION TABLE NOT FOUND)";
        if (k == STATUS_OFF_SHIP) return "ONLY ABOARD THE SHIP";
    }
    return "CLICK THE BUTTON TO REROLL";
}

static int AppendStr(char* out, int at, const char* s)
{
    while (s != NULL && *s != '\0')
    {
        out[at++] = *s++;
    }
    return at;
}

static int AppendUInt(char* out, int at, uint32_t v)
{
    char digits[12];
    int n = 0;
    do
    {
        digits[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0);
    while (n > 0) out[at++] = digits[--n];
    return at;
}

static int AppendHex(char* out, int at, uint32_t v)
{
    static const char kHex[] = "0123456789ABCDEF";
    int shift;

    out[at++] = '0';
    out[at++] = 'x';
    for (shift = 28; shift >= 0; shift -= 4) out[at++] = kHex[(v >> shift) & 0xFu];
    return at;
}

static float DrawObjectiveColumn(const HfDraw* d, float x, float y, const char* label, const uint32_t* ids, int count,
                                 int total, HfColour colour)
{
    char line[CARD_NAME_MAX + 24];
    int i, at;

    at = 0;
    at = AppendStr(line, at, label);
    line[at] = '\0';
    d->text(x, y, line, 14, HF_FACE_TITLE, HF_ALIGN_LEFT, colour);
    y += 22.0f;

    if (count <= 0)
    {
        d->text(x, y, "(none)", 12, HF_FACE_BODY, HF_ALIGN_LEFT, HF_RGBA(178, 184, 190, 255));
        return y + 21.0f;
    }

    for (i = 0; i < count; i++)
    {
        const char* name = ObjectiveNameOf(ids[i]);
        int k = 0;

        at = AppendHex(line, 0, ids[i]);
        at = AppendStr(line, at, "  ");
        if (name != NULL)
        {
            while (name[k] != '\0' && k < OBJECTIVE_NAME_MAX) line[at++] = name[k++];
            if (name[k] != '\0')
            {
                line[at++] = '.';
                line[at++] = '.';
            }
        }
        line[at] = '\0';
        d->text(x, y, line, 12, HF_FACE_BODY, HF_ALIGN_LEFT, colour);
        y += 21.0f;
    }

    if (total > count)
    {
        at = 0;
        at = AppendStr(line, at, "+");
        at = AppendUInt(line, at, (uint32_t)(total - count));
        at = AppendStr(line, at, " more");
        line[at] = '\0';
        d->text(x, y, line, 12, HF_FACE_BODY, HF_ALIGN_LEFT, HF_RGBA(178, 184, 190, 255));
        y += 21.0f;
    }
    return y;
}

static int InRect(float px, float py, float x0, float y0, float x1, float y1)
{
    return px >= x0 && px <= x1 && py >= y0 && py <= y1;
}

static int CompOptionCount(int kind) { return kind == 1 ? COMP_MAX + 1 : COMP_MAX + 2; }

static int CompOptionValue(int kind, int index)
{
    if (index <= 0) return COMP_OFF;
    return kind == 1 ? index : index - 1;
}

static int CompItemLimit(int kind) { return kind == 1 ? COMP_MAIN_ITEM_MAX : COMP_SIDE_ITEM_MAX; }

static const uint32_t* PickPoolOf(const CardInfo* c, int kind, int* n)
{
    if (kind == 1 && c->f_main_count > 0)
    {
        *n = c->f_main_count;
        return c->f_main_ids;
    }
    if (kind == 1)
    {
        *n = c->main_count;
        return c->main_ids;
    }
    *n = c->side_count;
    return c->side_ids;
}

static int StepsForMain(const CardInfo* c, uint32_t id)
{
    int i;
    for (i = 0; i < c->f_main_count; i++)
        if (c->f_main_ids[i] == id) return (int)c->f_main_steps[i];
    return 0;
}

static void CompStep(int kind, int delta)
{
    CompProfile* p;
    int low = kind == 1 ? 1 : 0;
    int v;

    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p == NULL)
    {
        UnlockComp();
        return;
    }
    v = kind == 1 ? p->main_v : p->side_v;
    if (delta > 0)
    {
        if (v <= COMP_OFF) v = low;
        else if (v < COMP_MAX) v++;
    }
    else
    {
        if (v > low) v--;
        else v = COMP_OFF;
    }
    if (kind == 1) p->main_v = v;
    else p->side_v = v;
    UnlockComp();
}

static void DrawStepper(const HfDraw* d, float box0, float box1, float y, int value, int hover_box, int hover_minus,
                        int hover_plus, int minus_on, int plus_on)
{
    float ys = y - 15.0f, ye = y + 15.0f;
    float m0 = box1 + 16.0f, m1 = m0 + 34.0f;
    float p0 = m1 + 8.0f, p1 = p0 + 34.0f;
    char buf[16];
    int at = 0;

    d->rect(box0, ys, box1, ye, hover_box ? HF_RGBA(52, 58, 64, 235) : HF_RGBA(30, 34, 38, 235),
            HF_RGBA(255, 220, 0, 160), 1);
    if (value <= COMP_OFF) at = AppendStr(buf, at, "OFF");
    else at = AppendUInt(buf, at, (uint32_t)value);
    buf[at] = '\0';
    d->text(box0 + 12, y, buf, 15, HF_FACE_TITLE, HF_ALIGN_LEFT, HF_RGBA(255, 255, 255, 255));
    d->text(box1 - 10, y, "[v]", 12, HF_FACE_BODY, HF_ALIGN_RIGHT, HF_RGBA(255, 220, 0, 200));

    d->rect(m0, ys, m1, ye, hover_minus ? HF_RGBA(56, 62, 68, 235) : HF_RGBA(30, 34, 38, 235),
            HF_RGBA(255, 220, 0, 120), 1);
    d->text((m0 + m1) * 0.5f, y, "-", 20, HF_FACE_TITLE, HF_ALIGN_CENTRE,
            minus_on ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(110, 116, 122, 255));

    d->rect(p0, ys, p1, ye, hover_plus ? HF_RGBA(56, 62, 68, 235) : HF_RGBA(30, 34, 38, 235),
            HF_RGBA(255, 220, 0, 120), 1);
    d->text((p0 + p1) * 0.5f, y, "+", 20, HF_FACE_TITLE, HF_ALIGN_CENTRE,
            plus_on ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(110, 116, 122, 255));
}

static void DrawMiniButton(const HfDraw* d, float x0, float y0, float x1, float y1, const char* label, int on)
{
    d->rect(x0, y0, x1, y1, on ? HF_RGBA(56, 62, 68, 235) : HF_RGBA(30, 34, 38, 235),
            HF_RGBA(255, 220, 0, 140), 1);
    d->text((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, label, 12, HF_FACE_BODY, HF_ALIGN_CENTRE,
            on ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(190, 196, 202, 255));
}

static void BuildObjectiveLabel(uint32_t id, int width, char* out, int cap)
{
    const char* name = ObjectiveNameOf(id);
    int at = 0, k = 0;

    if (out == NULL || cap < 2) return;
    if (id == 0)
    {
        at = AppendStr(out, at, "(pick target)");
    }
    else if (name == NULL)
    {
        at = AppendHex(out, at, id);
    }
    else
    {
        while (name[k] != '\0' && k < width && at < cap - 3) out[at++] = name[k++];
        if (name[k] != '\0')
        {
            out[at++] = '.';
            out[at++] = '.';
        }
    }
    out[at] = '\0';
}

static void DrawItemStepper(const HfDraw* d, float box0, float box1, float y, int value, int hover_box,
                            int hover_minus, int hover_plus, int minus_on, int plus_on)
{
    float ys = y - 14.0f, ye = y + 14.0f;
    float m0 = box1 + 10.0f, m1 = m0 + 30.0f;
    float p0 = m1 + 6.0f, p1 = p0 + 30.0f;
    char buf[16];
    int at = 0;

    d->rect(box0, ys, box1, ye, hover_box ? HF_RGBA(52, 58, 64, 235) : HF_RGBA(30, 34, 38, 235),
            HF_RGBA(255, 220, 0, 160), 1);
    at = AppendUInt(buf, at, (uint32_t)(value > 0 ? value : 0));
    buf[at] = '\0';
    d->text((box0 + box1) * 0.5f, y, buf, 15, HF_FACE_TITLE, HF_ALIGN_CENTRE, HF_RGBA(255, 255, 255, 255));

    d->rect(m0, ys, m1, ye, hover_minus ? HF_RGBA(56, 62, 68, 235) : HF_RGBA(30, 34, 38, 235),
            HF_RGBA(255, 220, 0, 120), 1);
    d->text((m0 + m1) * 0.5f, y, "-", 20, HF_FACE_TITLE, HF_ALIGN_CENTRE,
            minus_on ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(110, 116, 122, 255));

    d->rect(p0, ys, p1, ye, hover_plus ? HF_RGBA(56, 62, 68, 235) : HF_RGBA(30, 34, 38, 235),
            HF_RGBA(255, 220, 0, 120), 1);
    d->text((p0 + p1) * 0.5f, y, "+", 20, HF_FACE_TITLE, HF_ALIGN_CENTRE,
            plus_on ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(110, 116, 122, 255));
}

static uint32_t CompDefaultId(int kind, CompProfile* p, const CardInfo* cur, int have)
{
    const uint32_t* pools[2];
    int counts[2];
    int np = 1, pidx;
    CompItem* items;
    int n;
    int i, j, fallback = 0;

    if (!have || p == NULL) return 0;
    items = kind == 1 ? p->main_items : p->side_items;
    n = kind == 1 ? p->main_item_count : p->side_item_count;
    if (kind == 1)
    {

        pools[0] = cur->f_main_ids;
        counts[0] = cur->f_main_count;
        pools[1] = cur->main_ids;
        counts[1] = cur->main_count;
        np = 2;
    }
    else
    {
        pools[0] = cur->side_ids;
        counts[0] = cur->side_count;
    }
    if (n > COMP_ITEM_MAX) n = COMP_ITEM_MAX;
    for (pidx = 0; pidx < np; pidx++)
    {
        for (i = 0; i < counts[pidx]; i++)
        {
            int used = 0;
            for (j = 0; j < n; j++)
                if (items[j].id == pools[pidx][i]) used = 1;
            if (!used) return pools[pidx][i];
        }
        if (fallback == 0 && counts[pidx] > 0) fallback = pools[pidx][0];
    }
    return fallback;
}

static void CompAddItem(int kind, const CardInfo* cur, int have)
{
    CompProfile* p;

    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL)
    {
        if (kind == 1)
        {
            if (p->main_item_count < CompItemLimit(1))
            {
                int idx = p->main_item_count;
                p->main_items[idx].id = CompDefaultId(1, p, cur, have);
                p->main_items[idx].count = 1;
                if (idx < COMP_MAIN_ITEM_MAX)
                {

                    p->step_custom[idx] = 1;
                    p->step_n[idx] = 0;
                    memset(p->step_ids[idx], 0, sizeof p->step_ids[idx]);
                    memset(p->step_cnt[idx], 0, sizeof p->step_cnt[idx]);
                }
                p->main_item_count++;
            }
        }
        else
        {
            if (p->side_item_count < CompItemLimit(2))
            {
                p->side_items[p->side_item_count].id = CompDefaultId(2, p, cur, have);
                p->side_items[p->side_item_count].count = 1;
                p->side_item_count++;
            }
        }
    }
    UnlockComp();
}

static void CompRemoveItem(int kind, int index)
{
    CompProfile* p;

    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL)
    {
        CompItem* items;
        int n, i;

        items = kind == 1 ? p->main_items : p->side_items;
        n = kind == 1 ? p->main_item_count : p->side_item_count;
        if (index >= 0 && index < n && index < COMP_ITEM_MAX)
        {
            for (i = index; i + 1 < n; i++)
            {
                items[i] = items[i + 1];
                if (kind == 1 && i + 1 < COMP_MAIN_ITEM_MAX)
                {

                    p->step_custom[i] = p->step_custom[i + 1];
                    p->step_n[i] = p->step_n[i + 1];
                    memcpy(p->step_ids[i], p->step_ids[i + 1], sizeof p->step_ids[i]);
                    memcpy(p->step_cnt[i], p->step_cnt[i + 1], sizeof p->step_cnt[i]);
                }
            }
            memset(&items[n - 1], 0, sizeof items[n - 1]);
            if (kind == 1 && n - 1 < COMP_MAIN_ITEM_MAX)
            {
                p->step_custom[n - 1] = 1;
                p->step_n[n - 1] = 0;
                memset(p->step_ids[n - 1], 0, sizeof p->step_ids[n - 1]);
                memset(p->step_cnt[n - 1], 0, sizeof p->step_cnt[n - 1]);
            }
            if (kind == 1) p->main_item_count = n - 1;
            else p->side_item_count = n - 1;
        }
    }
    UnlockComp();
    InterlockedExchange(&g_comp_step_pick, 0);
    InterlockedExchange(&g_comp_prepick, 0);
}

static void CompSetItemId(int kind, int index, uint32_t id)
{
    CompProfile* p;
    CompItem* items;
    int n;

    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL)
    {
        items = kind == 1 ? p->main_items : p->side_items;
        n = kind == 1 ? p->main_item_count : p->side_item_count;
        if (index >= 0 && index < n && index < COMP_ITEM_MAX)
        {
            items[index].id = id;

            if (kind == 1 && index < COMP_MAIN_ITEM_MAX)
            {
                p->step_custom[index] = 1;
                p->step_n[index] = 0;
                memset(p->step_ids[index], 0, sizeof p->step_ids[index]);
                memset(p->step_cnt[index], 0, sizeof p->step_cnt[index]);
            }
        }
    }
    UnlockComp();
}

static int MainPrereqPoolOf(const CardInfo* c, uint32_t id, uint32_t* ids, uint8_t* cls, int cap)
{
    int i, k, d, n = 0;

    if (c == NULL || ids == NULL || cls == NULL || cap <= 0) return 0;
    for (i = 0; i < c->f_main_count; i++)
    {
        if (c->f_main_ids[i] != id) continue;
        for (k = 0; k < (int)c->f_main_steps[i] && n < cap; k++)
        {
            uint32_t oid = c->f_main_step_ids[i][k];
            if (oid == 0) continue;
            for (d = 0; d < n; d++)
                if (ids[d] == oid) break;
            if (d < n) continue;
            ids[n] = oid;
            cls[n] = 1;
            n++;
        }
        return n;
    }
    return 0;
}

static void CompStepAdd(int index, const CardInfo* cur)
{
    uint32_t pool[COMP_STEP_MAX * 2];
    uint8_t cls[COMP_STEP_MAX * 2];
    CompProfile* p;
    int i, k, n;

    if (index < 0 || index >= COMP_MAIN_ITEM_MAX) return;
    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL && index < p->main_item_count && (int)p->step_n[index] < COMP_STEP_MAX)
    {
        n = MainPrereqPoolOf(cur, p->main_items[index].id, pool, cls,
                             (int)(sizeof pool / sizeof pool[0]));
        k = (int)p->step_n[index];
        for (i = 0; i < n; i++)
        {
            int d, used = 0;
            for (d = 0; d < k; d++)
                if (p->step_ids[index][d] == pool[i]) used = 1;
            if (used) continue;
            p->step_ids[index][k] = pool[i];
            p->step_cnt[index][k] = 1;
            p->step_n[index] = (uint8_t)(k + 1);
            break;
        }
    }
    UnlockComp();
}

static void CompStepDel(int index, int slot)
{
    CompProfile* p;
    int n;

    if (index < 0 || index >= COMP_MAIN_ITEM_MAX) return;
    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL && index < p->main_item_count)
    {
        n = (int)p->step_n[index];
        if (slot >= 0 && slot < n && slot < COMP_STEP_MAX)
        {
            for (; slot + 1 < n; slot++)
            {
                p->step_ids[index][slot] = p->step_ids[index][slot + 1];
                p->step_cnt[index][slot] = p->step_cnt[index][slot + 1];
            }
            p->step_n[index] = (uint8_t)(n - 1);
            p->step_ids[index][n - 1] = 0;
            p->step_cnt[index][n - 1] = 0;
        }
    }
    UnlockComp();
}

static void CompStepIdSet(int index, int slot, uint32_t id)
{
    CompProfile* p;
    int n;

    if (index < 0 || index >= COMP_MAIN_ITEM_MAX) return;
    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL && index < p->main_item_count)
    {
        n = (int)p->step_n[index];
        if (slot >= 0 && slot < n && slot < COMP_STEP_MAX)
        {
            p->step_ids[index][slot] = id;
            p->step_cnt[index][slot] = 1;
        }
    }
    UnlockComp();
}

static void CompStepBump(int index, int slot, int delta)
{
    CompProfile* p;
    int n, v;

    if (index < 0 || index >= COMP_MAIN_ITEM_MAX) return;
    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL && index < p->main_item_count)
    {
        n = (int)p->step_n[index];
        if (slot >= 0 && slot < n && slot < COMP_STEP_MAX)
        {
            v = (int)p->step_cnt[index][slot] + delta;
            if (v < 0) v = 0;
            if (v > COMP_ITEM_COUNT_MAX) v = COMP_ITEM_COUNT_MAX;
            p->step_cnt[index][slot] = (uint8_t)v;
        }
    }
    UnlockComp();
}

static void CompStepItem(int kind, int index, int delta)
{
    CompProfile* p;
    CompItem* items;
    int n, v;

    LockComp();
    p = ProfileByKind((int)g_active_kind);
    if (p != NULL)
    {
        items = kind == 1 ? p->main_items : p->side_items;
        n = kind == 1 ? p->main_item_count : p->side_item_count;
        if (index >= 0 && index < n && index < COMP_ITEM_MAX)
        {
            v = items[index].count + delta;
            if (v < 0) v = 0;
            if (v > COMP_ITEM_COUNT_MAX) v = COMP_ITEM_COUNT_MAX;
            items[index].count = v;
        }
    }
    UnlockComp();
}

static int Draw(void* user, const HfDraw* d, const HfInput* in, float dt)
{
    const float w = 620.0f;
    float h = 700.0f;
    float x0, x1, y0, y1;
    float bx0, bx1, by0, by1;
    float hx0, hx1, hy0, hy1;
    float ty;
    float cy, my, sy, wy;
    float hy_m, iy_m, hy_s, iy_s, comp_warn_y;
    float mbx0, mbx1, mminus0, mminus1, mplus0, mplus1;
    float cbx0, cbx1;
    CardInfo cur;
    CompItem spec_main[COMP_ITEM_MAX], spec_side[COMP_ITEM_MAX];
    uint8_t step_custom[COMP_ITEM_MAX], step_n_snap[COMP_ITEM_MAX];
    uint32_t step_ids_snap[COMP_ITEM_MAX][COMP_STEP_MAX];
    uint8_t step_cnt_snap[COMP_ITEM_MAX][COMP_STEP_MAX];
    int step_pick, pre_pick;
    int have = 0;
    int tab;
    int open, drop, pick, pressed, consumed = 0;
    int hover, header_hover;
    int main_v, side_v, total;
    int specify, spec_main_n = 0, spec_side_n = 0;
    const char* status;
    int rerolls;
    int i;

    (void)user;
    (void)dt;

    if (in->closing) return 0;

    LockCards();
    if (g_card_valid)
    {
        cur = g_card;
        have = 1;
    }
    UnlockCards();

    memset(step_custom, 0, sizeof step_custom);
    memset(step_n_snap, 0, sizeof step_n_snap);
    memset(step_ids_snap, 0, sizeof step_ids_snap);
    memset(step_cnt_snap, 0, sizeof step_cnt_snap);
    specify = 0;
    main_v = COMP_OFF;
    side_v = COMP_OFF;
    LockComp();
    {
        CompProfile* p = ProfileByKind((int)g_active_kind);

        if (p != NULL)
        {
            specify = p->specify;
            main_v = p->main_v;
            side_v = p->side_v;
            spec_main_n = p->main_item_count;
            spec_side_n = p->side_item_count;
            if (spec_main_n < 0) spec_main_n = 0;
            if (spec_main_n > COMP_ITEM_MAX) spec_main_n = COMP_ITEM_MAX;
            if (spec_side_n < 0) spec_side_n = 0;
            if (spec_side_n > COMP_ITEM_MAX) spec_side_n = COMP_ITEM_MAX;
            for (i = 0; i < spec_main_n; i++) spec_main[i] = p->main_items[i];
            for (i = 0; i < spec_side_n; i++) spec_side[i] = p->side_items[i];
            for (i = 0; i < COMP_MAIN_ITEM_MAX; i++)
            {
                step_custom[i] = p->step_custom[i];
                step_n_snap[i] = p->step_n[i];
                memcpy(step_ids_snap[i], p->step_ids[i], sizeof step_ids_snap[i]);
                memcpy(step_cnt_snap[i], p->step_cnt[i], sizeof step_cnt_snap[i]);
            }
        }
    }
    UnlockComp();

    tab = (int)g_tab;
    if (tab < 0 || tab > 1) tab = 0;
    open = (int)g_pred_open;
    if (tab != 0) open = 0;
    if (tab == 0)
        h = open ? 940.0f : 700.0f;
    else if (specify)
    {

        h = 400.0f + 34.0f * (float)(spec_main_n + spec_side_n);
        if (h < 620.0f) h = 620.0f;
    }
    else
        h = 620.0f;

    x0 = (d->width - w) * 0.5f;
    x1 = x0 + w;
    y0 = (d->height - h) * 0.5f;
    y1 = y0 + h;

    mbx0 = x0 + 120.0f;
    mbx1 = mbx0 + 120.0f;
    mminus0 = mbx1 + 16.0f;
    mminus1 = mminus0 + 34.0f;
    mplus0 = mminus1 + 8.0f;
    mplus1 = mplus0 + 34.0f;
    cbx0 = x0 + 202.0f;
    cbx1 = cbx0 + 16.0f;
    cy = y0 + 176.0f;
    my = cy + 38.0f;
    sy = cy + 76.0f;
    wy = cy + 112.0f;
    hy_m = cy + 36.0f;
    iy_m = cy + 68.0f;
    hy_s = iy_m + (float)(spec_main_n * 34) + 8.0f;
    iy_s = hy_s + 32.0f;
    comp_warn_y = iy_s + (float)(spec_side_n * 34) + 20.0f;

    drop = (int)g_comp_drop;
    pick = (int)g_comp_pick;
    step_pick = (int)g_comp_step_pick;
    pre_pick = (int)g_comp_prepick;
    pressed = (in->pressed & HF_MOUSE_LEFT) != 0;
    if (specify)
    {
        total = 0;
        for (i = 0; i < spec_main_n; i++)
            if (spec_main[i].id != 0 && spec_main[i].count > 0) total += spec_main[i].count;
        for (i = 0; i < spec_side_n; i++)
            if (spec_side[i].id != 0 && spec_side[i].count > 0) total += spec_side[i].count;
    }
    else
    {
        total = (main_v > 0 ? main_v : 0) + (side_v > 0 ? side_v : 0);
    }

    if (pick != 0 && in->wheel != 0.0f &&
        InRect(in->x, in->y, x0 + 24.0f, y0 + 230.0f, x0 + 32.0f + COMP_PICK_W + 8.0f,
               y0 + 270.0f + (float)(COMP_PICK_ROWS) * COMP_PICK_ROW_H + 8.0f))
    {
        int kind = (pick - 1) / COMP_PICK_STRIDE + 1;
        int pool_n = 0;
        int max, scroll;

        (void)PickPoolOf(&cur, kind, &pool_n);
        max = (have ? pool_n : 0) - COMP_PICK_ROWS;
        if (max < 0) max = 0;
        scroll = (int)g_comp_scroll - (int)(in->wheel * 2.0f);
        if (scroll > max) scroll = max;
        if (scroll < 0) scroll = 0;
        InterlockedExchange(&g_comp_scroll, scroll);
    }

    else if (pick != 0 && pressed)
    {
        int kind = (pick - 1) / COMP_PICK_STRIDE + 1;
        int idx = (pick - 1) % COMP_PICK_STRIDE;
        float px = x0 + 32.0f;
        float py = y0 + 270.0f;
        int pool_n = 0;
        const uint32_t* pool = PickPoolOf(&cur, kind, &pool_n);

        if (have && pool_n > 0 &&
            InRect(in->x, in->y, px - 8.0f, py - 6.0f, px + COMP_PICK_W + 8.0f,
                   py + (float)(COMP_PICK_ROWS) * COMP_PICK_ROW_H + 6.0f))
        {
            int scroll = (int)g_comp_scroll;
            int row = (int)((in->y - py) / COMP_PICK_ROW_H);
            int ci = scroll + row;

            if (row >= 0 && row < COMP_PICK_ROWS && ci >= 0 && ci < pool_n)
                CompSetItemId(kind, idx, pool[ci]);
        }
        InterlockedExchange(&g_comp_pick, 0);
        consumed = 1;
    }

    else if (tab == 1 && specify && step_pick != 0 && pre_pick != 0 && pressed)
    {
        int pack = pre_pick - 1;
        int idx = pack / COMP_STEP_MAX;
        int slot = pack % COMP_STEP_MAX;
        uint32_t pool[COMP_STEP_MAX * 2];
        uint8_t cls[COMP_STEP_MAX * 2];
        int pool_n = 0, hit = 0;
        float px = x0 + 32.0f;
        float py = y0 + 270.0f;

        if (have && idx >= 0 && idx < spec_main_n)
            pool_n = MainPrereqPoolOf(&cur, spec_main[idx].id, pool, cls,
                                      (int)(sizeof pool / sizeof pool[0]));

        if (InRect(in->x, in->y, px - 8.0f, py - 6.0f, px + 4.0f * 138.0f + 8.0f,
                   py + 4.0f * 26.0f + 6.0f))
        {
            int col = (int)((in->x - px) / 138.0f);
            int row = (int)((in->y - py) / 26.0f);
            int ci = row * 4 + col;

            if (col >= 0 && col < 4 && row >= 0 && row < 4 && ci >= 0 && ci < pool_n)
            {
                CompStepIdSet(idx, slot, pool[ci]);
                hit = 1;
            }
        }
        if (!hit) InterlockedExchange(&g_comp_prepick, 0);
        consumed = 1;
    }

    else if (tab == 1 && specify && step_pick != 0 && pressed)
    {
        int idx = step_pick - 1;
        int n = 0, hit = 0, k;
        float px = x0 + 32.0f;
        float py = y0 + 270.0f;

        if (idx >= 0 && idx < COMP_ITEM_MAX) n = (int)step_n_snap[idx];

        if (InRect(in->x, in->y, px, py + 2.0f, px + 120.0f, py + 24.0f))
        {
            CompStepAdd(idx, &cur);
            hit = 1;
        }
        else
        {
            for (k = 0; k < n && k < COMP_STEP_MAX; k++)
            {
                float ry = py + 44.0f + (float)(k * 34);
                float bx0 = px, bx1 = px + 230.0f;
                float bm0 = px + 290.0f, bm1 = bm0 + 30.0f;
                float bp0 = bm1 + 6.0f, bp1 = bp0 + 30.0f;
                float dx0 = bp1 + 10.0f, dx1 = dx0 + 30.0f;

                if (InRect(in->x, in->y, bx0, ry - 14.0f, bx1, ry + 14.0f))
                {
                    InterlockedExchange(&g_comp_prepick, idx * COMP_STEP_MAX + k + 1);
                    hit = 1;
                }
                else if (InRect(in->x, in->y, bm0, ry - 14.0f, bm1, ry + 14.0f))
                {
                    CompStepBump(idx, k, -1);
                    hit = 1;
                }
                else if (InRect(in->x, in->y, bp0, ry - 14.0f, bp1, ry + 14.0f))
                {
                    CompStepBump(idx, k, 1);
                    hit = 1;
                }
                else if (InRect(in->x, in->y, dx0, ry - 14.0f, dx1, ry + 14.0f))
                {
                    CompStepDel(idx, k);
                    hit = 1;
                }
                if (hit) break;
            }
        }
        if (!hit)
        {
            InterlockedExchange(&g_comp_step_pick, 0);
            InterlockedExchange(&g_comp_prepick, 0);
        }
        consumed = 1;
    }

    else if (tab == 1 && !specify && drop != 0 && pressed)
    {
        float dy = drop == 1 ? my : sy;
        float dx0 = mbx0;
        float dy0 = dy + 18.0f;
        int cnt = CompOptionCount(drop);
        int rows = (cnt + COMP_OPTION_COLUMNS - 1) / COMP_OPTION_COLUMNS;

        if (InRect(in->x, in->y, dx0 - 6.0f, dy0 - 6.0f, dx0 + COMP_OPTION_COLUMNS * 160.0f + 6.0f,
                   dy0 + rows * 26.0f + 6.0f))
        {
            int col = (int)((in->x - dx0) / 160.0f);
            int row = (int)((in->y - dy0) / 26.0f);
            int idx = row * COMP_OPTION_COLUMNS + col;

            if (col >= 0 && col < COMP_OPTION_COLUMNS && row >= 0 && row < rows && idx < cnt)
            {
                CompProfile* pp;
                int v = CompOptionValue(drop, idx);

                LockComp();
                pp = ProfileByKind((int)g_active_kind);
                if (pp != NULL)
                {
                    if (drop == 1) pp->main_v = v;
                    else pp->side_v = v;
                }
                UnlockComp();
            }
        }
        InterlockedExchange(&g_comp_drop, 0);
        consumed = 1;
    }
    else if (pressed)
    {
        float tby0 = y0 + 116.0f;
        float tby1 = y0 + 148.0f;
        float tmid = (x0 + x1) * 0.5f;

        if (InRect(in->x, in->y, x0 + 32.0f, tby0, tmid, tby1))
        {
            InterlockedExchange(&g_tab, 0);
            InterlockedExchange(&g_comp_drop, 0);
            InterlockedExchange(&g_comp_pick, 0);
            InterlockedExchange(&g_comp_step_pick, 0);
            InterlockedExchange(&g_comp_prepick, 0);
            consumed = 1;
        }
        else if (InRect(in->x, in->y, tmid, tby0, x1 - 32.0f, tby1))
        {
            InterlockedExchange(&g_tab, 1);
            InterlockedExchange(&g_comp_drop, 0);
            InterlockedExchange(&g_comp_pick, 0);
            InterlockedExchange(&g_comp_step_pick, 0);
            InterlockedExchange(&g_comp_prepick, 0);
            consumed = 1;
        }
        else if (tab == 0)
        {

        }

        else if (InRect(in->x, in->y, cbx0, cy - 13.0f, cbx1 + 118.0f, cy + 13.0f))
        {
            if (!specify)
            {
                CompProfile* pp;
                int mc, sc;

                LockComp();
                pp = ProfileByKind((int)g_active_kind);
                if (pp != NULL) pp->specify = 1;
                mc = pp != NULL ? pp->main_item_count : 0;
                sc = pp != NULL ? pp->side_item_count : 0;
                UnlockComp();

                InterlockedExchange(&g_pred_open, 0);
                InterlockedExchange(&g_comp_drop, 0);
                InterlockedExchange(&g_comp_pick, 0);
                if (mc == 0) CompAddItem(1, &cur, have);
                if (sc == 0) CompAddItem(2, &cur, have);
            }
            else
            {
                CompProfile* pp;

                LockComp();
                pp = ProfileByKind((int)g_active_kind);
                if (pp != NULL) pp->specify = 0;
                UnlockComp();

                InterlockedExchange(&g_comp_pick, 0);
                InterlockedExchange(&g_comp_step_pick, 0);
            InterlockedExchange(&g_comp_prepick, 0);
            }
            consumed = 1;
        }
        else if (!specify)
        {
            if (InRect(in->x, in->y, mbx0, my - 15.0f, mbx1, my + 15.0f))
            {
                InterlockedExchange(&g_comp_drop, drop == 1 ? 0 : 1);
                consumed = 1;
            }
            else if (InRect(in->x, in->y, mminus0, my - 15.0f, mminus1, my + 15.0f))
            {
                CompStep(1, -1);
                consumed = 1;
            }
            else if (InRect(in->x, in->y, mplus0, my - 15.0f, mplus1, my + 15.0f))
            {
                CompStep(1, 1);
                consumed = 1;
            }
            else if (InRect(in->x, in->y, mbx0, sy - 15.0f, mbx1, sy + 15.0f))
            {
                InterlockedExchange(&g_comp_drop, drop == 2 ? 0 : 2);
                consumed = 1;
            }
            else if (InRect(in->x, in->y, mminus0, sy - 15.0f, mminus1, sy + 15.0f))
            {
                CompStep(2, -1);
                consumed = 1;
            }
            else if (InRect(in->x, in->y, mplus0, sy - 15.0f, mplus1, sy + 15.0f))
            {
                CompStep(2, 1);
                consumed = 1;
            }
        }
        else
        {

            int kind;

            for (kind = 1; kind <= 2; kind++)
            {
                int n = kind == 1 ? spec_main_n : spec_side_n;
                float head_y = kind == 1 ? hy_m : hy_s;
                float rows_y = kind == 1 ? iy_m : iy_s;
                float ar1 = x1 - 32.0f, ar0 = ar1 - 92.0f;
                float aa1 = ar0 - 8.0f, aa0 = aa1 - 108.0f;
                int k;

                if (InRect(in->x, in->y, aa0, head_y - 15.0f, aa1, head_y + 15.0f))
                {
                    CompAddItem(kind, &cur, have);
                    consumed = 1;
                    break;
                }

                for (k = 0; k < n; k++)
                {
                    float ry = rows_y + (float)(k * 34);
                    float nx0 = x0 + 120.0f, nx1 = nx0 + 170.0f;
                    float sx0 = nx1 + 10.0f, sx1 = sx0 + 44.0f;
                    float sm0 = sx1 + 10.0f, sm1 = sm0 + 30.0f;
                    float sp0 = sm1 + 6.0f, sp1 = sp0 + 30.0f;
                    float pr0 = sp1 + 10.0f, pr1 = pr0 + 92.0f;
                    float xr0 = x0 + 532.0f, xr1 = xr0 + 30.0f;

                    if (InRect(in->x, in->y, nx0, ry - 14.0f, nx1, ry + 14.0f))
                    {
                        InterlockedExchange(&g_comp_scroll, 0);
                        InterlockedExchange(&g_comp_pick, (kind - 1) * COMP_PICK_STRIDE + k + 1);
                        InterlockedExchange(&g_comp_step_pick, 0);
            InterlockedExchange(&g_comp_prepick, 0);
                        consumed = 1;
                        break;
                    }
                    if (InRect(in->x, in->y, sm0, ry - 14.0f, sm1, ry + 14.0f))
                    {
                        CompStepItem(kind, k, -1);
                        consumed = 1;
                        break;
                    }
                    if (InRect(in->x, in->y, sp0, ry - 14.0f, sp1, ry + 14.0f))
                    {
                        CompStepItem(kind, k, 1);
                        consumed = 1;
                        break;
                    }
                    if (kind == 1 && InRect(in->x, in->y, pr0, ry - 14.0f, pr1, ry + 14.0f))
                    {
                        InterlockedExchange(&g_comp_pick, 0);
                        InterlockedExchange(&g_comp_step_pick, step_pick == k + 1 ? 0 : k + 1);
                        consumed = 1;
                        break;
                    }
                    if (InRect(in->x, in->y, xr0, ry - 14.0f, xr1, ry + 14.0f))
                    {
                        CompRemoveItem(kind, k);
                        InterlockedExchange(&g_comp_pick, 0);
                        consumed = 1;
                        break;
                    }
                }
            }
        }
    }

    d->rect(0, 0, d->width, d->height, HF_RGBA(0, 0, 0, 150), 0, 0);

    d->rect(x0 + 6, y0 + 8, x1 + 6, y1 + 8, HF_RGBA(0, 0, 0, 120), 0, 0);
    d->rect(x0, y0, x1, y1, HF_RGBA(12, 14, 16, 235), HF_RGBA(255, 220, 0, 235), 2);
    d->rect(x0, y0, x1, y0 + 5, HF_RGBA(255, 220, 0, 255), 0, 0);

    d->text(x0 + 32, y0 + 40, "MISSION EDITOR", 30, HF_FACE_TITLE, HF_ALIGN_LEFT, HF_RGBA(255, 255, 255, 255));
    d->text(x0 + 32, y0 + 74, "Edit the missions you are viewing.", 15, HF_FACE_BODY, HF_ALIGN_LEFT,
            HF_RGBA(178, 184, 190, 255));
    d->text(x0 + 32, y0 + 96, "Exit the planet view and reopen it to see the new missions.", 15, HF_FACE_BODY,
            HF_ALIGN_LEFT, HF_RGBA(178, 184, 190, 255));

    {
        float tbx0 = x0 + 32.0f, tbx1 = x1 - 32.0f;
        float tby0 = y0 + 116.0f, tby1 = y0 + 148.0f;
        float tmid = (x0 + x1) * 0.5f;
        int h0 = InRect(in->x, in->y, tbx0, tby0, tmid, tby1);
        int h1 = InRect(in->x, in->y, tmid, tby0, tbx1, tby1);

        d->rect(tbx0, tby0, tmid, tby1,
                tab == 0 ? HF_RGBA(70, 62, 10, 255)
                         : (h0 ? HF_RGBA(44, 48, 54, 235) : HF_RGBA(26, 30, 34, 235)),
                HF_RGBA(255, 220, 0, 160), 1);
        d->rect(tmid, tby0, tbx1, tby1,
                tab == 1 ? HF_RGBA(70, 62, 10, 255)
                         : (h1 ? HF_RGBA(44, 48, 54, 235) : HF_RGBA(26, 30, 34, 235)),
                HF_RGBA(255, 220, 0, 160), 1);
        d->text((tbx0 + tmid) * 0.5f, (tby0 + tby1) * 0.5f, "MISSIONS", 15, HF_FACE_TITLE, HF_ALIGN_CENTRE,
                tab == 0 ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(150, 156, 162, 255));
        d->text((tmid + tbx1) * 0.5f, (tby0 + tby1) * 0.5f, "COMPOSITION", 15, HF_FACE_TITLE,
                HF_ALIGN_CENTRE, tab == 1 ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(150, 156, 162, 255));
    }

    if (tab == 0)
    {

        d->text(x0 + 32, y0 + 162, "CURRENT MISSION", 15, HF_FACE_TITLE, HF_ALIGN_LEFT,
                HF_RGBA(255, 220, 0, 255));
        if (!have)
        {
            d->text(x0 + 32, y0 + 192, "No mission card seen yet - open the planet view first.", 15,
                    HF_FACE_BODY, HF_ALIGN_LEFT, HF_RGBA(178, 184, 190, 255));
        }
        else
        {
            if (cur.name[0] != '\0')
            {
                d->text(x0 + 32, y0 + 192, cur.name, 20, HF_FACE_TITLE, HF_ALIGN_LEFT,
                        HF_RGBA(255, 255, 255, 255));
            }
            else
            {
                char line[64];
                int at = 0;
                at = AppendStr(line, at, "MISSION ");
                at = AppendUInt(line, at, cur.id != 0 ? cur.id : cur.row);
                line[at] = '\0';
                d->text(x0 + 32, y0 + 192, line, 20, HF_FACE_TITLE, HF_ALIGN_LEFT,
                        HF_RGBA(255, 255, 255, 255));
            }

            {
                char meta[192];
                int at = 0;
                const char* op = OperationNameOf(cur.id);

                at = AppendStr(meta, at, "N ");
                at = AppendUInt(meta, at, cur.level);
                at = AppendStr(meta, at, "    ");
                if (op != NULL)
                {

                    while (*op != '\0' && at < (int)sizeof meta - 1) meta[at++] = *op++;
                }
                else
                {
                    at = AppendHex(meta, at, cur.id);
                }
                meta[at] = '\0';
                d->text(x0 + 32, y0 + 220, meta, 14, HF_FACE_BODY, HF_ALIGN_LEFT,
                        HF_RGBA(178, 184, 190, 255));
            }
        }

        hx0 = x0 + 32;
        hx1 = x1 - 32;
        hy0 = y0 + 242;
        hy1 = y0 + 272;
        header_hover = InRect(in->x, in->y, hx0, hy0, hx1, hy1);
        d->rect(hx0, hy0, hx1, hy1, header_hover ? HF_RGBA(56, 62, 68, 235) : HF_RGBA(32, 36, 40, 235),
                HF_RGBA(255, 220, 0, 180), 1);
        d->text(hx0 + 12, (hy0 + hy1) * 0.5f, "MAP PREDICTION", 15, HF_FACE_TITLE, HF_ALIGN_LEFT,
                HF_RGBA(255, 220, 0, 255));
        d->text(hx1 - 12, (hy0 + hy1) * 0.5f, open ? "[ - ]" : "[ + ]", 15, HF_FACE_TITLE, HF_ALIGN_RIGHT,
                HF_RGBA(255, 220, 0, 255));
        if (!consumed && header_hover && pressed) InterlockedExchange(&g_pred_open, open ? 0 : 1);

        if (open)
        {
            ty = y0 + 284.0f;
            if (!have)
            {
                d->text(x0 + 40, ty, "No mission to predict yet.", 14, HF_FACE_BODY, HF_ALIGN_LEFT,
                        HF_RGBA(178, 184, 190, 255));
            }
            else
            {
                DrawObjectiveColumn(d, x0 + 40, ty, "MAIN", cur.main_ids,
                                    cur.main_count > 10 ? 10 : cur.main_count, cur.main_total,
                                    HF_RGBA(255, 220, 0, 255));
                DrawObjectiveColumn(d, x0 + 330, ty, "SIDE", cur.side_ids,
                                    cur.side_count > 16 ? 16 : cur.side_count, cur.side_total,
                                    HF_RGBA(150, 214, 255, 255));
            }
        }
    }
    else
    {

    d->text(x0 + 32, cy, "MISSION COMPOSITION", 15, HF_FACE_TITLE, HF_ALIGN_LEFT, HF_RGBA(255, 220, 0, 255));
    d->rect(cbx0, cy - 9.0f, cbx1, cy + 9.0f,
            specify ? HF_RGBA(120, 104, 0, 255) : HF_RGBA(30, 34, 38, 235), HF_RGBA(255, 220, 0, 180), 1);
    if (specify)
        d->text((cbx0 + cbx1) * 0.5f, cy, "X", 13, HF_FACE_TITLE, HF_ALIGN_CENTRE, HF_RGBA(255, 255, 255, 255));
    d->text(cbx1 + 8, cy, "SPECIFY CONTENT", 13, HF_FACE_BODY, HF_ALIGN_LEFT,
            specify ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(190, 196, 202, 255));
    {
        char pbuf[40];
        int at = 0;

        at = AppendStr(pbuf, at, "PROFILE: TYPE ");
        at = AppendUInt(pbuf, at, (uint32_t)(int)g_active_kind);
        pbuf[at] = '\0';
        d->text(x1 - 32, cy, pbuf, 12, HF_FACE_BODY, HF_ALIGN_RIGHT, HF_RGBA(140, 146, 152, 255));
    }

    if (!specify)
    {
        d->text(x0 + 32, my, "MAIN", 15, HF_FACE_TITLE, HF_ALIGN_LEFT, HF_RGBA(255, 220, 0, 255));
        DrawStepper(d, mbx0, mbx1, my, main_v, InRect(in->x, in->y, mbx0, my - 15.0f, mbx1, my + 15.0f),
                    InRect(in->x, in->y, mminus0, my - 15.0f, mminus1, my + 15.0f),
                    InRect(in->x, in->y, mplus0, my - 15.0f, mplus1, my + 15.0f), main_v > 1, main_v < COMP_MAX);

        d->text(x0 + 32, sy, "SIDE", 15, HF_FACE_TITLE, HF_ALIGN_LEFT, HF_RGBA(150, 214, 255, 255));
        DrawStepper(d, mbx0, mbx1, sy, side_v, InRect(in->x, in->y, mbx0, sy - 15.0f, mbx1, sy + 15.0f),
                    InRect(in->x, in->y, mminus0, sy - 15.0f, mminus1, sy + 15.0f),
                    InRect(in->x, in->y, mplus0, sy - 15.0f, mplus1, sy + 15.0f), side_v > 0, side_v < COMP_MAX);

        if (total > COMP_HUD_MAX)
            d->text(x0 + 32, wy, "WARNING: MAIN + SIDE EXCEED 16 - THE HUD MAY CRASH", 13, HF_FACE_BODY,
                    HF_ALIGN_LEFT, HF_RGBA(255, 96, 96, 255));
        else if (side_v >= COMP_MAX)
            d->text(x0 + 32, wy, "WARNING: SIDE AT 15 REACHES THE LIMIT - KEEP AT MOST 1 MAIN", 13, HF_FACE_BODY,
                    HF_ALIGN_LEFT, HF_RGBA(255, 220, 0, 255));
        else
            d->text(x0 + 32, wy, "OFF keeps the mission's own count.", 13, HF_FACE_BODY, HF_ALIGN_LEFT,
                    HF_RGBA(140, 146, 152, 255));
    }
    else
    {
        float yy;
        int kind, side_sum = 0;

        for (i = 0; i < spec_side_n; i++)
            if (spec_side[i].id != 0 && spec_side[i].count > 0) side_sum += spec_side[i].count;

        for (kind = 1; kind <= 2; kind++)
        {
            int n = kind == 1 ? spec_main_n : spec_side_n;
            CompItem* items = kind == 1 ? spec_main : spec_side;
            HfColour col = kind == 1 ? HF_RGBA(255, 220, 0, 255) : HF_RGBA(150, 214, 255, 255);
            float head_y = kind == 1 ? hy_m : hy_s;
            float rows_y = kind == 1 ? iy_m : iy_s;
            float ar1 = x1 - 32.0f, ar0 = ar1 - 92.0f;
            float aa1 = ar0 - 8.0f, aa0 = aa1 - 108.0f;
            int k;

            d->text(x0 + 32, head_y, kind == 1 ? "MAIN" : "SIDE", 15, HF_FACE_TITLE, HF_ALIGN_LEFT, col);

            DrawMiniButton(d, aa0, head_y - 13.0f, aa1, head_y + 13.0f, "ADD TARGET",
                           n < CompItemLimit(kind) &&
                               InRect(in->x, in->y, aa0, head_y - 13.0f, aa1, head_y + 13.0f));

            for (k = 0; k < n; k++)
            {
                float ry = rows_y + (float)(k * 34);
                float nx0 = x0 + 120.0f, nx1 = nx0 + 170.0f;
                float sx0 = nx1 + 10.0f, sx1 = sx0 + 44.0f;
                float sm0 = sx1 + 10.0f, sm1 = sm0 + 30.0f;
                float sp0 = sm1 + 6.0f, sp1 = sp0 + 30.0f;
                float xr0 = x0 + 532.0f, xr1 = xr0 + 30.0f;
                char label[CARD_NAME_MAX];
                int cnt = items[k].count;
                int steps = 0;

                if (kind == 1)
                    steps = step_custom[k] ? (int)step_n_snap[k] : StepsForMain(&cur, items[k].id);

                BuildObjectiveLabel(items[k].id, steps > 0 ? 18 : 22, label, (int)sizeof label);
                d->rect(nx0, ry - 14.0f, nx1, ry + 14.0f,
                        InRect(in->x, in->y, nx0, ry - 14.0f, nx1, ry + 14.0f) ? HF_RGBA(52, 58, 64, 235)
                                                                               : HF_RGBA(30, 34, 38, 235),
                        HF_RGBA(255, 220, 0, 140), 1);
                d->text(nx0 + 8, ry, label, 12, HF_FACE_BODY, HF_ALIGN_LEFT, HF_RGBA(255, 255, 255, 255));

                if (steps > 0)
                {
                    char badge[12];
                    int at = 0;
                    at = AppendStr(badge, at, "+");
                    at = AppendUInt(badge, at, (uint32_t)steps);
                    badge[at] = '\0';
                    d->text(nx1 - 6.0f, ry, badge, 11, HF_FACE_BODY, HF_ALIGN_RIGHT,
                            HF_RGBA(150, 214, 255, 235));
                }

                DrawItemStepper(d, sx0, sx1, ry, cnt, 0,
                                InRect(in->x, in->y, sm0, ry - 14.0f, sm1, ry + 14.0f),
                                InRect(in->x, in->y, sp0, ry - 14.0f, sp1, ry + 14.0f), cnt > 0,
                                cnt < COMP_ITEM_COUNT_MAX);

                if (kind == 1)
                {

                    DrawMiniButton(d, sp1 + 10.0f, ry - 13.0f, sp1 + 10.0f + 92.0f, ry + 13.0f, "PRE",
                                   step_pick == k + 1 ||
                                       InRect(in->x, in->y, sp1 + 10.0f, ry - 13.0f, sp1 + 10.0f + 92.0f,
                                              ry + 13.0f));
                }

                DrawMiniButton(d, xr0, ry - 13.0f, xr1, ry + 13.0f, "X",
                               InRect(in->x, in->y, xr0, ry - 13.0f, xr1, ry + 13.0f));
            }
        }

        yy = comp_warn_y;
        if (total > COMP_HUD_MAX)
            d->text(x0 + 32, yy, "WARNING: MAIN + SIDE EXCEED 16 - THE HUD MAY CRASH", 13, HF_FACE_BODY,
                    HF_ALIGN_LEFT, HF_RGBA(255, 96, 96, 255));
        else if (side_sum >= COMP_MAX)
            d->text(x0 + 32, yy, "WARNING: SIDE AT 15 REACHES THE LIMIT - KEEP AT MOST 1 MAIN", 13, HF_FACE_BODY,
                    HF_ALIGN_LEFT, HF_RGBA(255, 220, 0, 255));
        else
            d->text(x0 + 32, yy, "Specified targets replace the mission's own objectives.", 13, HF_FACE_BODY,
                    HF_ALIGN_LEFT, HF_RGBA(140, 146, 152, 255));
    }
    }

    if (tab == 0)
    {

        bx0 = x0 + 32;
        bx1 = x1 - 32;
        by0 = y1 - 154.0f;
        by1 = by0 + 62.0f;
        hover = InRect(in->x, in->y, bx0, by0, bx1, by1);
        d->rect(bx0, by0, bx1, by1, hover ? HF_RGBA(255, 220, 0, 255) : HF_RGBA(196, 166, 0, 235),
                HF_RGBA(255, 240, 140, 255), 2);
        d->text((bx0 + bx1) * 0.5f, (by0 + by1) * 0.5f, "RANDOMIZE MISSIONS", 22, HF_FACE_TITLE,
                HF_ALIGN_CENTRE, HF_RGBA(16, 18, 20, 255));

        if (!consumed && hover && pressed)
        {
            if (InterlockedExchange(&g_reroll_request, 1) == 0) SetStatus(STATUS_WORKING);
        }

        status = StatusLine();
        d->text(x0 + 32, y1 - 56, status, 16, HF_FACE_BODY, HF_ALIGN_LEFT, HF_RGBA(255, 220, 0, 255));

        rerolls = (int)g_rerolls;
        if (rerolls > 0)
        {
            char buf[40];
            int at = 0;
            at = AppendStr(buf, at, "REROLLS: ");
            at = AppendUInt(buf, at, (uint32_t)rerolls);
            buf[at] = '\0';
            d->text(x1 - 32, y1 - 56, buf, 14, HF_FACE_BODY, HF_ALIGN_RIGHT, HF_RGBA(255, 220, 0, 200));
        }
    }

    d->text((x0 + x1) * 0.5f, y1 - 24, "ESC - RETURN TO THE GAME", 15, HF_FACE_BODY, HF_ALIGN_CENTRE,
            HF_RGBA(178, 184, 190, 255));

    if (tab == 1 && !specify && drop != 0)
    {
        float dy = drop == 1 ? my : sy;
        float lx0 = mbx0;
        float ly0 = dy + 18.0f;
        int cnt = CompOptionCount(drop);
        int rows = (cnt + COMP_OPTION_COLUMNS - 1) / COMP_OPTION_COLUMNS;
        int cur_val = drop == 1 ? main_v : side_v;
        int i;

        d->rect(lx0 - 6.0f, ly0 - 6.0f, lx0 + COMP_OPTION_COLUMNS * 160.0f + 6.0f, ly0 + rows * 26.0f + 6.0f,
                HF_RGBA(18, 20, 24, 250), HF_RGBA(255, 220, 0, 200), 1);
        for (i = 0; i < cnt; i++)
        {
            int col = i % COMP_OPTION_COLUMNS;
            int row = i / COMP_OPTION_COLUMNS;
            float ox0 = lx0 + col * 160.0f;
            float oy0 = ly0 + row * 26.0f;
            int val = CompOptionValue(drop, i);
            char buf[16];
            int at = 0;

            if (val == cur_val)
                d->rect(ox0 + 2.0f, oy0 + 1.0f, ox0 + 158.0f, oy0 + 25.0f, HF_RGBA(70, 62, 10, 255), 0, 0);
            else if (InRect(in->x, in->y, ox0, oy0, ox0 + 160.0f, oy0 + 26.0f))
                d->rect(ox0 + 2.0f, oy0 + 1.0f, ox0 + 158.0f, oy0 + 25.0f, HF_RGBA(44, 48, 54, 255), 0, 0);
            if (val <= COMP_OFF) at = AppendStr(buf, at, "OFF");
            else at = AppendUInt(buf, at, (uint32_t)val);
            buf[at] = '\0';
            d->text(ox0 + 80.0f, oy0 + 13.0f, buf, 14, HF_FACE_BODY, HF_ALIGN_CENTRE,
                    HF_RGBA(255, 255, 255, 255));
        }
    }

    if (tab == 1 && pick != 0 && specify)
    {
        int kind = (pick - 1) / COMP_PICK_STRIDE + 1;
        int idx = (pick - 1) % COMP_PICK_STRIDE;
        int pool_n = 0;
        const uint32_t* pool = PickPoolOf(&cur, kind, &pool_n);
        int n = have ? pool_n : 0;
        int view = n < COMP_PICK_ROWS ? (n > 0 ? n : 1) : COMP_PICK_ROWS;
        int scroll = (int)g_comp_scroll;
        int start, c, end;
        int cur_id = 0;
        float px = x0 + 32.0f;
        float py = y0 + 270.0f;

        if (scroll > n - view) scroll = n - view;
        if (scroll < 0) scroll = 0;
        start = scroll;
        end = start + view;
        if (end > n) end = n;

        if (kind == 1 && idx >= 0 && idx < spec_main_n) cur_id = (int)spec_main[idx].id;
        if (kind == 2 && idx >= 0 && idx < spec_side_n) cur_id = (int)spec_side[idx].id;

        d->rect(px - 8.0f, py - 40.0f, px + COMP_PICK_W + 8.0f, py + (float)view * COMP_PICK_ROW_H + 8.0f,
                HF_RGBA(18, 20, 24, 252), HF_RGBA(255, 220, 0, 220), 2);
        d->text(px, py - 24.0f, kind == 1 ? "PICK MAIN TARGET (FACTION)" : "PICK SIDE TARGET", 14,
                HF_FACE_TITLE, HF_ALIGN_LEFT,
                kind == 1 ? HF_RGBA(255, 220, 0, 255) : HF_RGBA(150, 214, 255, 255));

        if (n > view)
        {
            char pg[32];
            int at = 0;

            at = AppendUInt(pg, at, (uint32_t)(start + 1));
            at = AppendStr(pg, at, "-");
            at = AppendUInt(pg, at, (uint32_t)end);
            at = AppendStr(pg, at, " / ");
            at = AppendUInt(pg, at, (uint32_t)n);
            at = AppendStr(pg, at, "   SCROLL");
            pg[at] = '\0';
            d->text(px + COMP_PICK_W, py - 24.0f, pg, 12, HF_FACE_BODY, HF_ALIGN_RIGHT,
                    HF_RGBA(200, 206, 212, 255));
        }

        if (end <= start)
        {
            d->text(px + 8.0f, py + 14.0f, "(no targets available)", 13, HF_FACE_BODY, HF_ALIGN_LEFT,
                    HF_RGBA(178, 184, 190, 255));
        }
        else
        {
            for (c = start; c < end; c++)
            {
                float oy = py + (float)(c - start) * COMP_PICK_ROW_H;
                char label[CARD_NAME_MAX];

                if ((int)pool[c] == cur_id)
                    d->rect(px - 4.0f, oy + 1.0f, px + COMP_PICK_W + 4.0f, oy + 25.0f,
                            HF_RGBA(70, 62, 10, 255), 0, 0);
                else if (InRect(in->x, in->y, px - 4.0f, oy, px + COMP_PICK_W + 4.0f, oy + 26.0f))
                    d->rect(px - 4.0f, oy + 1.0f, px + COMP_PICK_W + 4.0f, oy + 25.0f,
                            HF_RGBA(44, 48, 54, 255), 0, 0);

                BuildObjectiveLabel(pool[c], 60, label, (int)sizeof label);
                d->text(px + 8.0f, oy + 13.0f, label, 12, HF_FACE_BODY, HF_ALIGN_LEFT,
                        HF_RGBA(255, 255, 255, 255));
            }
        }
    }

    if (tab == 1 && specify && pick == 0 && step_pick != 0)
    {
        int idx = step_pick - 1;
        int n = 0, c;
        float px = x0 + 32.0f;
        float py = y0 + 270.0f;
        float rows_top = py + 44.0f;

        if (idx >= 0 && idx < COMP_ITEM_MAX) n = (int)step_n_snap[idx];

        d->rect(px - 8.0f, py - 44.0f, px + 4.0f * 138.0f + 8.0f, rows_top + (float)(n * 34) + 8.0f,
                HF_RGBA(18, 20, 24, 252), HF_RGBA(255, 220, 0, 220), 2);
        d->text(px, py - 28.0f, "PREREQUISITES (STEP)", 14, HF_FACE_TITLE, HF_ALIGN_LEFT,
                HF_RGBA(255, 220, 0, 255));

        DrawMiniButton(d, px, py + 2.0f, px + 120.0f, py + 24.0f, "ADD PREREQ",
                       n < COMP_STEP_MAX && InRect(in->x, in->y, px, py + 2.0f, px + 120.0f, py + 24.0f));

        for (c = 0; c < n && c < COMP_STEP_MAX; c++)
        {
            float ry = rows_top + (float)(c * 34);
            float bx0 = px, bx1 = px + 230.0f;
            float vx0 = bx1 + 10.0f, vx1 = vx0 + 40.0f;
            float m0 = vx1 + 10.0f, m1 = m0 + 30.0f;
            float p0 = m1 + 6.0f, p1 = p0 + 30.0f;
            float dx0 = p1 + 10.0f, dx1 = dx0 + 30.0f;
            char label[CARD_NAME_MAX];
            int cnt = (int)step_cnt_snap[idx][c];

            BuildObjectiveLabel(step_ids_snap[idx][c], 26, label, (int)sizeof label);
            d->rect(bx0, ry - 14.0f, bx1, ry + 14.0f,
                    InRect(in->x, in->y, bx0, ry - 14.0f, bx1, ry + 14.0f) ? HF_RGBA(52, 58, 64, 235)
                                                                            : HF_RGBA(30, 34, 38, 235),
                    HF_RGBA(255, 220, 0, 140), 1);
            d->text(bx0 + 8, ry, label, 12, HF_FACE_BODY, HF_ALIGN_LEFT, HF_RGBA(255, 255, 255, 255));

            DrawItemStepper(d, vx0, vx1, ry, cnt, 0,
                            InRect(in->x, in->y, m0, ry - 14.0f, m1, ry + 14.0f),
                            InRect(in->x, in->y, p0, ry - 14.0f, p1, ry + 14.0f), cnt > 0,
                            cnt < COMP_ITEM_COUNT_MAX);

            DrawMiniButton(d, dx0, ry - 13.0f, dx1, ry + 13.0f, "X",
                           InRect(in->x, in->y, dx0, ry - 13.0f, dx1, ry + 13.0f));
        }
    }

    if (tab == 1 && specify && pick == 0 && step_pick != 0 && pre_pick != 0)
    {
        int pack = pre_pick - 1;
        int idx = pack / COMP_STEP_MAX;
        int slot = pack % COMP_STEP_MAX;
        uint32_t pool[COMP_STEP_MAX * 2];
        uint8_t cls[COMP_STEP_MAX * 2];
        int pool_n = 0, c;
        uint32_t cur_id = 0;
        float px = x0 + 32.0f;
        float py = y0 + 270.0f;

        if (have && idx >= 0 && idx < spec_main_n)
            pool_n = MainPrereqPoolOf(&cur, spec_main[idx].id, pool, cls,
                                      (int)(sizeof pool / sizeof pool[0]));
        if (idx >= 0 && idx < COMP_ITEM_MAX && slot >= 0 && slot < (int)step_n_snap[idx])
            cur_id = step_ids_snap[idx][slot];

        d->rect(px - 8.0f, py - 40.0f, px + 4.0f * 138.0f + 8.0f, py + 4.0f * 26.0f + 8.0f,
                HF_RGBA(18, 20, 24, 252), HF_RGBA(255, 220, 0, 220), 2);
        d->text(px, py - 24.0f, "PICK PREREQUISITE (STEP)", 14, HF_FACE_TITLE, HF_ALIGN_LEFT,
                HF_RGBA(255, 220, 0, 255));

        if (pool_n <= 0)
        {
            d->text(px + 8.0f, py + 14.0f, "(no prerequisite candidates)", 13, HF_FACE_BODY, HF_ALIGN_LEFT,
                    HF_RGBA(178, 184, 190, 255));
        }
        else
        {
            for (c = 0; c < pool_n && c < COMP_STEP_MAX * 2; c++)
            {
                int col = c % 4;
                int row = c / 4;
                float ox = px + (float)(col * 138);
                float oy = py + (float)(row * 26);
                char label[CARD_NAME_MAX];

                if ((int)pool[c] == (int)cur_id)
                    d->rect(ox + 2.0f, oy + 1.0f, ox + 136.0f, oy + 25.0f, HF_RGBA(70, 62, 10, 255), 0, 0);
                else if (InRect(in->x, in->y, ox, oy, ox + 138.0f, oy + 26.0f))
                    d->rect(ox + 2.0f, oy + 1.0f, ox + 136.0f, oy + 25.0f, HF_RGBA(44, 48, 54, 255), 0, 0);

                BuildObjectiveLabel(pool[c], 17, label, (int)sizeof label);
                d->text(ox + 8.0f, oy + 13.0f, label, 11, HF_FACE_BODY, HF_ALIGN_LEFT,
                        cls[c] == 1 ? HF_RGBA(255, 255, 255, 255) : HF_RGBA(150, 214, 255, 255));
            }
        }
    }

    return 1;
}

static int CanOpen(void* user)
{
    (void)user;
    return 1;
}

HF_MOD_EXPORT int hellforge_mod_init(const HfApi* api, HfMod* mod)
{
    HfScreen screen;

    if (api->version < 17) return 1; // needs add_screen

    g_api = api;
    g_mod = mod;
    g_rng = (uint32_t)GetTickCount64() | 1u;

    g_gens[0].name = "GenerateRegionMissions";
    g_gens[1].name = "GenerateCampaignPlanetMissions";
    g_gens[2].name = "GenerateDefencePlanetMissions";

    memset(&screen, 0, sizeof screen);
    screen.size = sizeof screen;
    screen.name = "Mission reroll";
    screen.key = 'M'; // M toggles the panel
    screen.flags = HF_SCREEN_MODAL; // modal: captures input while open, ESC closes
    screen.draw = Draw;
    screen.can_open = CanOpen;

    g_screen = api->add_screen(mod, &screen);
    if (g_screen == 0)
    {
        api->log(mod, "add_screen 被拒绝：M 面板不可用");
    }

    api->on(mod, HF_EVENT_GAME_LOADED, GameLoaded, NULL);
    api->on_game_thread(mod, Tick, NULL);

    api->log(mod, "已加载：按 M 打开面板（当前任务、地图预测、任务构成），ESC 返回游戏");
    return 0;
}
