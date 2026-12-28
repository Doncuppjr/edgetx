/*
 * Copyright (C) EdgeTX
 *
 * Based on code named
 *   opentx - https://github.com/opentx/opentx
 *   th9x - http://code.google.com/p/th9x
 *   er9x - http://code.google.com/p/er9x
 *   gruvin9x - http://code.google.com/p/gruvin9x
 *
 * License GPLv2: http://www.gnu.org/licenses/gpl-2.0.html
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include "standalone_lua.h"

#include "dma2d.h"
#include "keys.h"
#include "lua/lua_event.h"
#include "view_main.h"

#if defined(_WIN32) || defined(_WIN64)
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif

#ifdef ETX_ELRS_PROBE
#include "elrs_ui.inc"
#endif
lua_State *lsStandalone = nullptr;

#if defined(LUA_ALLOCATOR_TRACER)
LuaMemTracer lsStandaloneTrace;

static void luaStandaloneHook(lua_State * L, lua_Debug *ar)
{
  if (ar->event == LUA_HOOKLINE) {
    lua_getinfo(L, "nSl", ar);
    LuaMemTracer * tracer = &lsStandaloneTrace;
    if (tracer->alloc || tracer->free) {
      TRACE("LT: [+%u,-%u] %s:%d", tracer->alloc, tracer->free, tracer->script, tracer->lineno);
    }
    tracer->script = ar->source;
    tracer->lineno = ar->currentline;
    tracer->alloc = 0;
    tracer->free = 0;
  }
}
#endif // #if defined(LUA_ALLOCATOR_TRACER)

static void luaStandaloneInit()
{
#if defined(USE_CUSTOM_ALLOCATOR)
  lsStandalone = lua_newstate(custom_l_alloc, nullptr);   //we use our own allocator!
#elif defined(LUA_ALLOCATOR_TRACER)
  memclear(&lsStandaloneTrace, sizeof(lsStandaloneTrace));
  lsStandaloneTrace.script = "lua_newstate(scripts)";
  lsStandalone = lua_newstate(tracer_alloc, &lsStandaloneTrace);   //we use tracer allocator
#else
  lsStandalone = luaL_newstate();   //we use Lua default allocator
#endif
  if (lsStandalone) {
    // install our panic handler
    extern int custom_lua_atpanic(lua_State *L);
    lua_atpanic(lsStandalone, &custom_lua_atpanic);

#if defined(LUA_ALLOCATOR_TRACER)
    lua_sethook(lsStandalone, luaStandaloneHook, LUA_MASKLINE);
#endif

    // protect libs and constants registration
    PROTECT_LUA() {
      luaRegisterLibraries(lsStandalone);
    } else {
      luaClose(&lsStandalone);
    }
    UNPROTECT_LUA();
  }
}

void luaExecStandalone(const char * filename)
{
  if (lsStandalone == nullptr)
    luaStandaloneInit();

  PROTECT_LUA() {
    if (luaLoadScriptFileToState(lsStandalone, filename, LUA_SCRIPT_LOAD_MODE) == SCRIPT_OK) {
      if (lua_pcall(lsStandalone, 0, 1, 0) == LUA_OK && lua_istable(lsStandalone, -1)) {
        int initFunction = LUA_REFNIL, runFunction = LUA_REFNIL;
        bool lvglLayout = false;

        for (lua_pushnil(lsStandalone); lua_next(lsStandalone, -2); lua_pop(lsStandalone, 1)) {
          const char * key = lua_tostring(lsStandalone, -2);
          if (!strcmp(key, "init")) {
            initFunction = luaL_ref(lsStandalone, LUA_REGISTRYINDEX);
            lua_pushnil(lsStandalone);
          } else if (!strcmp(key, "run")) {
            runFunction = luaL_ref(lsStandalone, LUA_REGISTRYINDEX);
            lua_pushnil(lsStandalone);
          } else if (!strcasecmp(key, "useLvgl")) {
            lvglLayout = lua_toboolean(lsStandalone, -1);
          }
        }

        StandaloneLuaWindow::setup(lvglLayout, initFunction, runFunction);
      }
      else {
        TRACE("luaLoadFile(%s): Error parsing script: %s", filename, lua_tostring(lsStandalone, -1));
      }
    }
  }
  else {
    // error while loading Lua widget/theme,
    // do not disable whole Lua state, just ingnore bad script
    return;
  }
  UNPROTECT_LUA();
}

// singleton instance
StandaloneLuaWindow* StandaloneLuaWindow::_instance;

StandaloneLuaWindow::StandaloneLuaWindow(bool useLvgl, int initFn, int runFn) :
    Window(MainWindow::instance(), {0, 0, LCD_W, LCD_H}),
    useLvgl(useLvgl), initFunction(initFn), runFunction(runFn)
{
  setWindowFlag(OPAQUE);

  etx_solid_bg(lvobj);

  luaScriptManager = this;

  pushLayer(true);

  MainWindow::instance()->enableWidgetRefresh(false);

  if (useLvglLayout()) {
    padAll(PAD_ZERO);
    etx_scrollbar(lvobj);

    lv_obj_t* lbl = etx_label_create(lvobj, FONT_XL_INDEX);
    lv_obj_set_pos(lbl, 0, 0);
    lv_obj_set_size(lbl, LCD_W, LCD_H);
    etx_solid_bg(lbl, COLOR_THEME_PRIMARY1_INDEX);
    etx_txt_color(lbl, COLOR_THEME_PRIMARY2_INDEX);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_pad_top(lbl, (LCD_H - EdgeTxStyles::STD_FONT_HEIGHT) / 2, LV_PART_MAIN);
    lv_label_set_text(lbl, STR_LOADING);
  } else {
    lcdBuffer = new BitmapBuffer(BMP_RGB565, LCD_W, LCD_H);
#ifdef ETX_LV96
    auto canvas = lcdBuffer->addCanvas(this);
    // The legacy tool owns an opaque screen-sized canvas. Its transparent
    // object style must not force painting the solid window underneath.
    lv_obj_add_event_cb(canvas, [](lv_event_t* e) {
#ifdef LIVE_RENDER_PROBE
      extern unsigned dmaProbeMode;
      if (dmaProbeMode == 1 || dmaProbeMode == 8) return;
#endif
      auto obj = lv_event_get_current_target(e);
      auto info = static_cast<lv_cover_check_info_t*>(lv_event_get_param(e));
      auto img = lv_canvas_get_img(obj);
      if (!info || !info->area || info->res == LV_COVER_RES_MASKED ||
          !img || img->header.cf != LV_COLOR_FORMAT_RGB565 ||
          img->header.w != LCD_W || img->header.h != LCD_H ||
          lv_image_get_rotation(obj) || lv_image_get_scale_x(obj) != LV_SCALE_NONE ||
          lv_image_get_scale_y(obj) != LV_SCALE_NONE ||
          lv_obj_get_style_opa(obj, LV_PART_MAIN) != LV_OPA_COVER ||
          lv_obj_get_style_image_opa(obj, LV_PART_MAIN) != LV_OPA_COVER)
        return;
      lv_area_t bounds;
      lv_obj_get_content_coords(obj, &bounds);
      if (lv_area_get_width(&bounds) == LCD_W && lv_area_get_height(&bounds) == LCD_H &&
          lv_area_is_in(info->area, &bounds, 0))
        info->res = LV_COVER_RES_COVER;
    }, LV_EVENT_COVER_CHECK, nullptr);
#else
    lcdBuffer->addCanvas(this);
#endif

    lcdBuffer->clear();
    lcdBuffer->drawText(LCD_W / 2, LCD_H / 2 - EdgeTxStyles::STD_FONT_HEIGHT, STR_LOADING,
                      FONT(L) | COLOR_THEME_PRIMARY2 | CENTERED);
    setWindowFlag(NO_FOCUS | NO_SCROLL);

    lv_group_add_obj(lv_group_get_default(), lvobj);
    lv_group_set_editing(lv_group_get_default(), true);
  }

  // setup LUA event handler
  setupHandler(this);

  lua_gc(lsStandalone, LUA_GCCOLLECT, 0);

  // Pause function and mixer scripts
  prevLuaState = luaState;
  luaState = INTERPRETER_PAUSED;

#if defined(USE_HATS_AS_KEYS)
  setTransposeHatsForLUA(true);
#endif

  onClosing([=]() {
    // In case keyboard was open when window closed
    Keyboard::hideKeyboard();

    luaL_unref(lsStandalone, LUA_REGISTRYINDEX, initFunction);
    luaL_unref(lsStandalone, LUA_REGISTRYINDEX, runFunction);
    luaLcdBuffer = nullptr;

#ifdef ETX_ELRS_PROBE
    elrsTest::active=0;
    elrsTest::event=0;
#endif
    luaClose(&lsStandalone);
    if (lcdBuffer) delete lcdBuffer;
    lcdBuffer = nullptr;

    luaScriptManager = nullptr;

    _instance = nullptr;

#if defined(USE_HATS_AS_KEYS)
    setTransposeHatsForLUA(false);
#endif

    luaState = prevLuaState;

    luaEmptyEventBuffer();

    MainWindow::instance()->enableWidgetRefresh(true);
  });
}

void StandaloneLuaWindow::setup(bool useLvgl, int initFn, int runFn)
{
  if (_instance == nullptr)
    _instance = new StandaloneLuaWindow(useLvgl, initFn, runFn);
}

StandaloneLuaWindow* StandaloneLuaWindow::instance()
{
  return _instance;
}

void StandaloneLuaWindow::checkEvents()
{
  Window::checkEvents();

  if (initFunction != LUA_REFNIL) {
    lua_rawgeti(lsStandalone, LUA_REGISTRYINDEX, initFunction);
    if (lua_pcall(lsStandalone, 0, 0, 0) != LUA_OK) {
      luaShowError();
    }
    luaL_unref(lsStandalone, LUA_REGISTRYINDEX, initFunction);
    initFunction = LUA_REFNIL;
    return;
  }

  // Set global LUA LCD buffer
  luaLcdBuffer = lcdBuffer;
  luaLcdAllowed = !useLvglLayout();

  LuaEventData evt;
  // Pull a new event from the buffer
  luaNextEvent(&evt);
#ifdef ETX_ELRS_PROBE
  if(elrsTest::active && elrsTest::event){evt.event=elrsTest::event;elrsTest::event=0;}
#endif
  if (evt.event == EVT_KEY_LONG(KEY_EXIT)) {
    killEvents(evt.event);
    closeWindow();
  } else {
    if (runFunction != LUA_REFNIL) {
      lua_rawgeti(lsStandalone, LUA_REGISTRYINDEX, runFunction);

      lua_pushunsigned(lsStandalone, evt.event);
      int inputsCount = 1;

#if defined(HARDWARE_TOUCH)
      if (IS_TOUCH_EVENT(evt.event)) {
        luaPushTouchEventTable(lsStandalone, &evt);
        inputsCount += 1;
      }
#endif

#ifdef ETX_ELRS_PROBE
      if(elrsTest::active) ++elrsTest::calls;
#endif
      if (lua_pcall(lsStandalone, inputsCount, 1, 0) != LUA_OK) {
        luaShowError();
      } else {
        if (lua_isnumber(lsStandalone, -1)) {
          int scriptResult = lua_tointeger(lsStandalone, -1);
          lua_pop(lsStandalone, 1);  /* pop returned value */
          if (scriptResult != 0) {
            closeWindow();
          } else {
            if (useLvglLayout() && !scriptDisabled) {
              PROTECT_LUA() {
                // callRefs reports its own errors; avoid reporting twice
                if (!callRefs(lsStandalone) && !scriptDisabled) {
                  luaShowError();
                }
              } else {
                luaShowError();
              }
              UNPROTECT_LUA();
            } else {
              invalidate();
            }
          }
        } else if (lua_isstring(lsStandalone, -1)) {
          char nextScript[FF_MAX_LFN+1];
          strncpy(nextScript, lua_tostring(lsStandalone, -1), FF_MAX_LFN);
          nextScript[FF_MAX_LFN] = '\0';
          _instance = nullptr;
          lua_settop(lsStandalone, 0);
          closeWindow();
          luaExecStandalone(nextScript);
        }
      }
    }
  }

  // Kill global LUA LCD buffer
  luaLcdBuffer = nullptr;
  luaLcdAllowed = false;
}

void StandaloneLuaWindow::onClicked() { LuaScriptManager::onClickedEvent(); }

void StandaloneLuaWindow::onCancel() { LuaScriptManager::onCancelEvent(); }

void StandaloneLuaWindow::onEvent(event_t evt)
{
  LuaScriptManager::onLuaEvent(evt);
}

void StandaloneLuaWindow::popupPaint(BitmapBuffer* dc, coord_t x, coord_t y, coord_t w, coord_t h,
                                     const char* text, const char* info)
{
  // popup background
  dc->drawSolidFilledRect(x, y, w, POPUP_HEADER_HEIGHT, COLOR_THEME_FOCUS);

  // title bar
  dc->drawText(x + PAD_SMALL,
               y + (POPUP_HEADER_HEIGHT - getFontHeight(FONT(STD))) / 2, text,
               COLOR_THEME_PRIMARY2);

  dc->drawSolidFilledRect(x, y + POPUP_HEADER_HEIGHT, w,
                          h - POPUP_HEADER_HEIGHT, COLOR_THEME_SECONDARY3);

  dc->drawText(x + PAD_SMALL, y + POPUP_HEADER_HEIGHT + EdgeTxStyles::STD_FONT_HEIGHT, info,
               COLOR_THEME_SECONDARY1);
}

bool StandaloneLuaWindow::displayPopup(event_t event, uint8_t type,
                                       const char* text, const char* info,
                                       bool& result)
{
  if (useLvgl) return true;

  // transparent background
  lcdBuffer->drawFilledRect(0, 0, LCD_W, LCD_H, SOLID, COLOR_THEME_PRIMARY1,
                            OPACITY(5));

  popupPaint(lcdBuffer, POPUP_X, POPUP_Y, LCD_W - POPUP_X * 2, LCD_H - POPUP_Y * 2, text, info);

  // TRACE("displayPopup(event = 0x%x)", event);
  if (event == EVT_KEY_BREAK(KEY_EXIT)) {
    result = false;
    return true;
  } else if (event == EVT_KEY_BREAK(KEY_ENTER)) {
    result = true;
    return true;
  }

  return false;
}

void StandaloneLuaWindow::clear()
{
  clearRefs(lsStandalone);
  Window::clear();
}

void StandaloneLuaWindow::luaShowError()
{
#ifdef ETX_ELRS_PROBE
  if(elrsTest::active) ++elrsTest::errors;
#endif
  if (runFunction != LUA_REFNIL) luaL_unref(lsStandalone, LUA_REGISTRYINDEX, runFunction);
  runFunction = LUA_REFNIL;
  scriptDisabled = true;
  extern void luaError(lua_State *L, uint8_t error);
  luaError(lsStandalone, SCRIPT_SYNTAX_ERROR);
}

void StandaloneLuaWindow::showError(bool firstCall, const char* title, const char* msg)
{
  if (runFunction != LUA_REFNIL) luaL_unref(lsStandalone, LUA_REGISTRYINDEX, runFunction);
  runFunction = LUA_REFNIL;
  scriptDisabled = true;
  if (!errorModal) {
    lv_obj_set_scroll_dir(lvobj, LV_DIR_NONE);
    errorModal = lv_obj_create(lvobj);
    lv_obj_set_pos(errorModal, lv_obj_get_scroll_x(lvobj), lv_obj_get_scroll_y(lvobj));
    lv_obj_set_size(errorModal, LCD_W, LCD_H);
    etx_bg_color(errorModal, COLOR_BLACK_INDEX);
    etx_obj_add_style(errorModal, styles->bg_opacity_75, LV_PART_MAIN);
    errorTitle = etx_label_create(errorModal, FONT_L_INDEX);
    lv_obj_set_pos(errorTitle, ERR_TTL_X, ERR_TTL_Y);
    lv_obj_set_size(errorTitle, LCD_W - ERR_TTL_X * 2, EdgeTxStyles::UI_ELEMENT_HEIGHT);
    etx_txt_color(errorTitle, COLOR_THEME_PRIMARY2_INDEX);
    etx_solid_bg(errorTitle, COLOR_THEME_SECONDARY1_INDEX);
    etx_obj_add_style(errorTitle, styles->text_align_center, LV_PART_MAIN);
    errorMsg = etx_label_create(errorModal);
    lv_obj_set_pos(errorMsg, ERR_TTL_X, ERR_MSG_Y);
    lv_obj_set_size(errorMsg, LCD_W - ERR_TTL_X * 2, LCD_H - ERR_MSG_HO);
    lv_obj_set_style_pad_all(errorMsg, PAD_SMALL, LV_PART_MAIN);
    etx_txt_color(errorMsg, COLOR_THEME_PRIMARY1_INDEX);
    etx_solid_bg(errorMsg, COLOR_THEME_SECONDARY3_INDEX);
    etx_obj_add_style(errorMsg, styles->text_align_center, LV_PART_MAIN);
  }

  lv_label_set_text(errorTitle, title);
  lv_label_set_text(errorMsg, msg);
}
