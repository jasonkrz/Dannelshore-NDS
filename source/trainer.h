// Class trainers (content/trainers.json via tools/pack_tables.py): NPCs in the
// major cities who offer a class change at the end of their dialogue. The only
// way to change class. Beginners at min_level+ only; permanent.
#pragma once
#include <nds.h>

#define TRAINER_MAX_CLASSES 6

typedef struct {
    const char *npcFile;            // matches NpcData.file ("npcs/<key>.bin")
    u32 classes[TRAINER_MAX_CLASSES];   // class key hashes
    u8 classCount, minLevel;
    const char *offer, *lowLevel, *already;
    bool anyClass;                  // any class may take it (not only Beginners): Tam's Homesteader
    const char *notYet;             // said before Brann has explained the classes (main quest)
} TrainerDef;

int Trainer_ForNpc(int npc);        // trainer index, -1 = not a trainer
// it teaches you now: your level, and
// Quartermaster Brann's talk on the classes done (the main quest's Standard Issue sends you to him)
bool Trainer_Open(int trainer);
// Classes this trainer teaches, as class ids (unknown keys skipped). Returns the count.
int Trainer_Classes(int trainer, u8 out[TRAINER_MAX_CLASSES]);
