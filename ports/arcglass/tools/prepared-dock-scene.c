/* Prepared artwork uses the same native selection state as the live renderer.
 * This browser target has no graphics, OS, media or networking imports. */
#include "scene.h"
#include <stdint.h>
#define WEB(name) __attribute__((export_name(name)))
static ag_home_scene scene;
static int started;
WEB("begin") int begin(uint32_t upper, uint32_t lower) {
    uint64_t revision = ((uint64_t)upper << 32) | lower;
    if (started || !ag_home_scene_init(&scene, revision, 0)) return 0;
    started = 1;
    return scene.area == AG_HOME_AREA_DOCK && scene.index == 0;
}
WEB("slot") int slot(void) {
    return started && scene.area == AG_HOME_AREA_DOCK ? (int)scene.index : -1;
}
WEB("move") int move(unsigned value, uint32_t milliseconds) {
    int before = slot();
    if (!((value == AG_HOME_KEY_RIGHT && before == 0) ||
          (value == AG_HOME_KEY_LEFT && before == 1))) return 0;
    ag_home_scene_intent intent;
    return ag_home_scene_input(&scene, (ag_home_scene_key)value, milliseconds, &intent) &&
           intent.kind == AG_HOME_INTENT_NONE && slot() == 1-before;
}
