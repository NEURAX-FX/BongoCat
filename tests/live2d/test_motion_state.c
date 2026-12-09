#include "live2d_internal.h"
#include "test.h"

#include <stdio.h>
#include <string.h>

int bongo_cat_test_failures;

static L2dMotionStateCurve make_param(const char *id, float start, float end,
    float normal, int index) {
    L2dMotionStateCurve c;
    memset(&c, 0, sizeof(c));
    snprintf(c.target, sizeof(c.target), "Parameter");
    snprintf(c.id, sizeof(c.id), "%s", id);
    c.start = start; c.end = end; c.normal = normal;
    c.parameter = index; c.part = -1;
    return c;
}

static L2dMotionStateCurve make_part(const char *id, float start, float end,
    float normal, int index) {
    L2dMotionStateCurve c;
    memset(&c, 0, sizeof(c));
    snprintf(c.target, sizeof(c.target), "PartOpacity");
    snprintf(c.id, sizeof(c.id), "%s", id);
    c.start = start; c.end = end; c.normal = normal;
    c.parameter = -1; c.part = index;
    return c;
}

static L2dMotionState make_motion(const char *group, int index,
    L2dMotionStateCurve *curves, size_t count) {
    L2dMotionState s;
    memset(&s, 0, sizeof(s));
    snprintf(s.group, sizeof(s.group), "%s", group);
    s.index = index;
    s.curves = curves;
    s.curve_count = count;
    return s;
}

int main(void) {
    L2dMotionStateCurve show_c[] = {make_param("Visible", 0.0f, 1.0f, 0.0f, 4)};
    L2dMotionStateCurve hide_c[] = {make_param("Visible", 1.0f, 0.0f, 0.0f, 4)};
    L2dMotionState show = make_motion("toggle", 6, show_c, 1);
    L2dMotionState hide = make_motion("toggle", 9, hide_c, 1);
    bool enabled = false;
    CHECK(l2d_motion_toggle_pair(&show, &hide, &enabled));
    CHECK(enabled);

    L2dMotionStateCurve pshow_c[] = {make_part("Accessory", 0.0f, 1.0f, 0.0f, 3)};
    L2dMotionStateCurve phide_c[] = {make_part("Accessory", 1.0f, 0.0f, 0.0f, 3)};
    L2dMotionState part_show = make_motion("parts", 1, pshow_c, 1);
    L2dMotionState part_hide = make_motion("parts", 8, phide_c, 1);
    CHECK(l2d_motion_toggle_pair(&part_show, &part_hide, &enabled));
    CHECK(enabled);
    CHECK(l2d_motion_enables_state(&part_show));
    CHECK(!l2d_motion_enables_state(&part_hide));
    CHECK(l2d_motion_enables_state(&show));
    CHECK(!l2d_motion_enables_state(&hide));

    L2dMotionStateCurve one_c[] = {make_param("Rotation", 360.0f, 45.0f, 0.0f, 4)};
    L2dMotionState one_shot = make_motion("action", 16, one_c, 1);
    one_shot.self_contained = true;
    CHECK(!l2d_motion_enables_state(&one_shot));

    CHECK(l2d_motion_run_clears_selection(true, true, false));
    CHECK(!l2d_motion_run_clears_selection(false, true, false));
    CHECK(!l2d_motion_run_clears_selection(true, false, false));
    CHECK(!l2d_motion_run_clears_selection(true, true, true));

    enabled = true;
    CHECK(l2d_motion_toggle_pair(&hide, &show, &enabled));
    CHECK(!enabled);

    L2dMotionStateCurve mshow_c[] = {
        make_param("Left", 0.0f, 1.0f, 0.0f, 1),
        make_param("Right", 0.0f, 1.0f, 0.0f, 2)};
    L2dMotionStateCurve mhide_c[] = {
        make_param("Left", 1.0f, 0.0f, 0.0f, 1),
        make_param("Right", 1.0f, 0.0f, 0.0f, 2)};
    L2dMotionState multi_show = make_motion("other", 3, mshow_c, 2);
    L2dMotionState multi_hide = make_motion("other", 20, mhide_c, 2);
    CHECK(l2d_motion_toggle_pair(&multi_show, &multi_hide, &enabled));
    CHECK(enabled);

    L2dMotionState wrong_group = hide;
    snprintf(wrong_group.group, sizeof(wrong_group.group), "different");
    CHECK(!l2d_motion_toggle_pair(&show, &wrong_group, &enabled));

    L2dMotionStateCurve contra_c[] = {
        make_param("Left", 1.0f, 0.0f, 0.0f, 1),
        make_param("Right", 1.0f, 0.0f, 1.0f, 2)};
    L2dMotionState contradictory = make_motion("other", 21, contra_c, 2);
    CHECK(!l2d_motion_toggle_pair(&multi_show, &contradictory, &enabled));

    L2dMotionStateCurve miss_c[] = {make_param("Visible", 1.0f, 0.0f, 0.0f, -1)};
    L2dMotionState missing_param = make_motion("toggle", 9, miss_c, 1);
    CHECK(!l2d_motion_toggle_pair(&show, &missing_param, &enabled));

    if (bongo_cat_test_failures) return 1;
    puts("motion state checks passed");
    return 0;
}
