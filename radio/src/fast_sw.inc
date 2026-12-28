bool etx_sw_run(lv_draw_unit_t * unit, lv_draw_task_t * t)
{
#if LV_USE_OS == LV_OS_NONE && LV_DRAW_SW_DRAW_UNIT_CNT == 1
    if(unit->dispatch_cb != dispatch || t->preferred_draw_unit_id != DRAW_UNIT_ID_SW)
        return false;
    lv_draw_sw_unit_t * sw = (lv_draw_sw_unit_t *)unit;
    if(sw->task_act) return false;
    sw->task_act = t;
    t->state = LV_DRAW_TASK_STATE_IN_PROGRESS;
    execute_drawing(t);
    t->state = LV_DRAW_TASK_STATE_FINISHED;
    sw->task_act = NULL;
    return true;
#else
    LV_UNUSED(unit);
    LV_UNUSED(t);
    return false;
#endif
}
