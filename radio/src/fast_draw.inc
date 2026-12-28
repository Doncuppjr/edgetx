// Bench LVGL 9.6 single synchronous software unit. A busy slot is never
// overwritten. Nested tasks and offscreen layers keep the normal allocator.
extern int rp_stock_renderer(void);
extern bool etx_sw_run(lv_draw_unit_t *, lv_draw_task_t *);
static _Alignas(8) unsigned char etx_slot[512];
static bool etx_busy;

static lv_draw_task_t * etx_alloc(lv_layer_t * layer, size_t bytes, lv_draw_task_type_t type)
{
    if(!etx_busy && !rp_stock_renderer() && !layer->draw_task_head &&
       !layer->parent && !layer->next && type != LV_DRAW_TASK_TYPE_LAYER &&
       bytes <= sizeof(etx_slot) && !_draw_info.task_running) {
        etx_busy = true;
        lv_memset(etx_slot, 0, bytes);
        return (lv_draw_task_t *)etx_slot;
    }
    return lv_malloc_zeroed(bytes);
}

static bool etx_dispatch(lv_layer_t * layer, lv_draw_task_t * t)
{
    if((void *)t != etx_slot || layer->draw_task_head != t || t->next ||
       layer->parent || layer->next || t->state != LV_DRAW_TASK_STATE_WAITING ||
       !layer->draw_buf || !layer->draw_buf->data) return false;
    lv_display_t * disp = lv_refr_get_disp_refreshing();
    lv_draw_unit_t * unit = _draw_info.unit_head;
    if(!disp || disp->layer_head != layer || !unit || unit->next) return false;

    RP_SCOPE(176, NULL);
    if(!etx_sw_run(unit, t)) return false;
    rp_count(21, 1);
    // Nested work enqueued during execution is still owned by the scheduler.
    layer->draw_task_head = t->next;
    lv_draw_cleanup_task(t);
    lv_draw_dispatch_request();
    return true;
}
