#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>

MYMODCFG(local.npcinspector, NpcInspector, 1.0, user)

#define SCAN_RANGE 10.0f
#define UPDATE_MS  700

struct CVector { float x, y, z; };
typedef uint8_t (*Bool1_t)(void*);
typedef void*   (*Wanted_t)(int);
typedef void*   (*FindTask_t)(void*, int);
typedef void    (*Help_t)(const char*, uint16_t*, bool, bool, bool, unsigned);

static Bool1_t IsAlive = nullptr;
static Wanted_t FindWanted = nullptr;
static FindTask_t FindActiveTask = nullptr;
static Help_t SetHelp = nullptr;
static uint32_t* g_timeMs = nullptr;
static uint8_t** g_pedPool = nullptr;

static void* g_lastPlayer = nullptr;
static uint32_t g_lastScan = 0;

static void Say(const char* txt) {
    if(!SetHelp || !txt) return;
    uint16_t w[220]; int i = 0;
    for(; txt[i] && i < 219; ++i) w[i] = (uint16_t)(uint8_t)txt[i];
    w[i] = 0; SetHelp("NPCINF", w, true, false, false, 1500);
}
static void GetPos(void* e, CVector* o) {
    uint8_t* m = *(uint8_t**)((uint8_t*)e + 0x14);
    const float* p = m ? (const float*)(m + 0x30) : (const float*)((uint8_t*)e + 4);
    o->x = p[0]; o->y = p[1]; o->z = p[2];
}
static inline int PedType(void* p) { return *(int*)((uint8_t*)p + 0x59C); }
static inline uint8_t* Veh(void* p) { return *(uint8_t**)((uint8_t*)p + 0x590); }

static uint8_t* FindTargetNpc(void* self) {
    uint8_t* pp = g_pedPool ? *g_pedPool : nullptr; if(!pp) return nullptr;
    uint8_t *obj = *(uint8_t**)pp, *flg = *(uint8_t**)(pp + 4); int sz = *(int*)(pp + 8);
    if(!obj || !flg || sz <= 0) return nullptr; if(sz > 140) sz = 140;

    CVector me; GetPos(self, &me);
    uint8_t* m = *(uint8_t**)((uint8_t*)self + 0x14);
    const float* fwd = m ? (const float*)(m + 0x10) : nullptr;
    uint8_t* best = nullptr; float bd2 = SCAN_RANGE * SCAN_RANGE;

    for(int i = 0; i < sz; ++i) {
        if(flg[i] & 0x80) continue;
        uint8_t* p = obj + (size_t)i * 0x7CC;
        if(p == self || Veh(p) || !IsAlive(p)) continue;
        CVector q; GetPos(p, &q);
        float dx = q.x-me.x, dy = q.y-me.y, dz = q.z-me.z, d2 = dx*dx+dy*dy+dz*dz;
        if(d2 > bd2) continue;
        if(fwd && d2 > 1.5f && (dx*fwd[0] + dy*fwd[1]) <= 0.65f * sqrtf(d2)) continue;
        bd2 = d2; best = p;
    }
    return best;
}

static const char* TypeName(int pt) {
    switch(pt) {
        case 4:  return "Civil (Homem)";
        case 5:  return "Civil (Mulher)";
        case 6:  return "Policial";
        case 7:  return "Ballas";
        case 8:  return "Grove Street";
        case 9:  return "Los Santos Vagos";
        case 10: return "San Fierro Rifa";
        case 11: return "Da Nang Boys";
        case 12: return "Mafia";
        case 13: return "Triads";
        case 14: return "Varrios Los Aztecas";
        case 17: return "Paramedico";
        case 18: return "Bombeiro";
        case 19: case 20: case 21: return "Criminoso de Rua";
        case 22: return "Prostituta";
        default: return "Pedestre";
    }
}

static const char* RivalsOf(int pt) {
    switch(pt) {
        case 6:  return "Gangues e Criminosos";
        case 7:  return "Grove, Vagos, Aztecas";
        case 8:  return "Ballas, Vagos";
        case 9:  return "Grove, Aztecas, Ballas";
        case 10: return "Aztecas, Triads";
        case 11: return "Triads, Rifa";
        case 12: return "Triads, Da Nang";
        case 13: return "Da Nang, Mafia, Rifa";
        case 14: return "Vagos, Ballas, Rifa";
        case 19: case 20: case 21: return "Policia, Civis";
        default: return "Nenhum";
    }
}

DECL_HOOKv(PlayerPed_ProcessControl, void* self)
{
    PlayerPed_ProcessControl(self);
    uint32_t now = *g_timeMs;
    if(self != g_lastPlayer || now < g_lastScan) { g_lastPlayer = self; g_lastScan = now; return; }
    if(now - g_lastScan < UPDATE_MS) return;
    g_lastScan = now;

    uint8_t* npc = FindTargetNpc(self);
    if(!npc) return;

    int pt = PedType(npc);
    int hp = (int)*(float*)(npc + 0x544);
    int maxHp = (int)*(float*)(npc + 0x548);
    int arm = (int)*(float*)(npc + 0x54C);
    if(maxHp < hp) maxHp = hp;

    uint8_t* w = (uint8_t*)FindWanted(-1);
    int stars = w ? *(int*)(w + 0x2C) : 0;

    uint8_t* in = *(uint8_t**)(npc + 0x440);
    uint8_t* kt = in ? (uint8_t*)FindActiveTask(in + 4, 1000) : nullptr;
    bool attackingPlayer = kt && (*(void**)(kt + 0x10) == self);

    int prob = 10;
    const char* hostLvl = "Baixa";
    if(attackingPlayer) { prob = 100; hostLvl = "Extrema"; }
    else if(pt == 7 || pt == 9) { prob = 85; hostLvl = "Alta"; }
    else if(pt == 10 || pt == 11 || pt == 12 || pt == 14) { prob = 55; hostLvl = "Media"; }
    else if(pt == 19 || pt == 20 || pt == 21) { prob = 65; hostLvl = "Alta"; }
    else if(pt == 6) { prob = (stars > 0) ? 95 : 15; hostLvl = (stars > 0) ? "Extrema" : "Media"; }
    else if(pt == 8 || pt == 13) { prob = 5; hostLvl = "Baixa (Aliado)"; }
    else if(pt == 4 || pt == 5 || pt == 17 || pt == 18) { prob = 10; hostLvl = "Baixa"; }

    char buf[220];
    if(arm > 0) {
        snprintf(buf, sizeof(buf),
            "Tipo: %s~n~Vida: %d/%d | Colete: %d~n~Hostilidade: %s (%d%% contra CJ)~n~Rivais: %s",
            TypeName(pt), hp, maxHp, arm, hostLvl, prob, RivalsOf(pt));
    } else {
        snprintf(buf, sizeof(buf),
            "Tipo: %s~n~Vida: %d/%d~n~Hostilidade: %s (%d%% contra CJ)~n~Rivais: %s",
            TypeName(pt), hp, maxHp, hostLvl, prob, RivalsOf(pt));
    }
    Say(buf);
}

#define SYM(v, t, n) if(!(v = (t)aml->GetSym(h, n))) return
extern "C" void OnModLoad()
{
    void* h = aml->GetLibHandle("libGTASA.so"); if(!h) return;
    SYM(IsAlive, Bool1_t, "_ZNK4CPed7IsAliveEv");
    SYM(FindWanted, Wanted_t, "_Z16FindPlayerWantedi");
    SYM(FindActiveTask, FindTask_t, "_ZNK12CTaskManager20FindActiveTaskByTypeEi");
    SYM(SetHelp, Help_t, "_ZN4CHud14SetHelpMessageEPKcPtbbbj");
    SYM(g_timeMs, uint32_t*, "_ZN6CTimer22m_snTimeInMillisecondsE");
    SYM(g_pedPool, uint8_t**, "_ZN6CPools11ms_pPedPoolE");

    HOOKSYM(PlayerPed_ProcessControl, h, "_ZN10CPlayerPed14ProcessControlEv");
}
