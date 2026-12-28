#include "cseries.h"
#include "math/real_math.h"
#include "tag_files/tag_groups.h"
#include "scenario/scenario_definitions.h"
#include <stddef.h>

long scenario_offsets[4] = {
	offsetof(struct scenario, type),
	offsetof(struct scenario, vehicles),
	offsetof(struct scenario, vehicle_palette),
	offsetof(struct scenario, netgame_equipment),
};
