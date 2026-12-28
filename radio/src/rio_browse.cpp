/*
 * Copyright (C) EdgeTX
 * SPDX-License-Identifier: GPL-2.0-only
 */

#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
#include "edgetx.h"
#include "hal/switch_driver.h"
#include "hal/usb_driver.h"
#include "hal/adc_driver.h"
#include "lib_file.h"
#include "translations/tts/tts.h"
#include "lua/lua_api.h"
#include "bluetooth_driver.h"
#include "storage/modelslist.h"
#include "strhelpers.h"
#include "curves.h"
#include "gui/gui_common.h"
#include "gvars.h"
#include "os/time.h"
#include "telemetry/telemetry_sensors.h"
#include "mixes.h"
#include "mixer_scheduler.h"
#if defined(CROSSFIRE)
#include "telemetry/crossfire.h"
#endif
#include "pulses/modules_helpers.h"
#include "tasks/mixer_task.h"
#include "rio_model_files.h"
#include "switches.h"
#if defined(LUA_MODEL_SCRIPTS)
#include "lua/lua_api.h"
#endif
#if defined(USBJ_EX)
#include "usb_joystick.h"
#endif
#if defined(GUI) && defined(COLORLCD)
#include "gui/colorlcd/menus.h"
#include "view_main.h"
#include "view_text.h"
#endif

namespace {

enum Page : uint8_t { Catalog = 1, Inputs, Mixes, Outputs, Telemetry, Curves, LogicalSwitches, SpecialFunctions, FlightModePage, GlobalVariables, TimerPage, ModelSetupPage, RfModules, TrainerPage, ModelMetadata, UsbJoystickPage, HeliPage, FunctionSwitchPage, ModelNotes, ModelScripts };
constexpr unsigned RowsPerRead = 12;
constexpr unsigned FragmentBytes = 13;
constexpr uint16_t MixSpecOffset = 0x8000;
constexpr uint16_t MixChoiceOffset = 0x4000;
constexpr uint16_t CurveChoiceOffset = MixSpecOffset | MixChoiceOffset;
constexpr uint16_t SwitchChoices = 0x2000;
constexpr uint16_t ChoiceIndexMask = 0x1fff;
constexpr uint16_t InvertedChoice = 0x8000;
constexpr uint8_t MixFieldEdit = 0x40;
constexpr uint8_t OutputFieldEdit = 0xc0;
constexpr uint8_t SensorFieldEdit = 0x20;
// Keep the existing Anchor request envelope. Regular telemetry cursors
// use byte-sized indices and the high bits for sensor details and choices.
constexpr uint16_t CurveBrowseRoute = 0x2000;
constexpr uint16_t LogicalBrowseRoute = 0x1000;
constexpr uint16_t SpecialBrowseRoute = CurveBrowseRoute | LogicalBrowseRoute;
constexpr uint16_t FlightBrowseRoute = 0x0800;
// Curve and flight selectors never use both route bits.
constexpr uint16_t GVarBrowseRoute = CurveBrowseRoute | FlightBrowseRoute;
constexpr uint8_t GVarEditMarker = 0x70;
constexpr unsigned GVarNameParts = (LEN_GVAR_NAME + 1) / 2;
enum GVarField : uint8_t {
  GVarUnit = 1, GVarPrecision, GVarMinimum, GVarMaximum, GVarPopup,
  GVarReference = 8, GVarLocalValue = 24, GVarName = 40
};
static_assert(MAX_GVARS <= 16 && MAX_FLIGHT_MODES <= 16);
constexpr uint16_t BrowseSwitchInverted = 0x0400;
constexpr uint16_t FlightTrimQuery = 0xc000;
// Curve selectors do not use the flight route bit. Global Variable
// selectors use only the low byte of the cursor and the detail bit.
constexpr uint16_t TimerBrowseRoute = GVarBrowseRoute | 0x0200;
// Logical-switch detail requests use a low slot index and never set bit 11.
constexpr uint16_t SetupBrowseRoute = 0x9800;
constexpr uint16_t SetupRouteMask = 0xf800;
// A logical-switch browse uses bit 12. With no query flags set, bit 11
// cannot be part of its row index, so this range is available to RF.
constexpr uint16_t RfBrowseRoute = 0x1800;
constexpr uint8_t RfEditMarker = 0x31;
constexpr unsigned RfInternalSpec = 0x100, RfExternalSpec = 0x140;
constexpr unsigned RfInternalTypes = 0x300, RfExternalTypes = 0x340, RfArmingSwitches = 0x400;
enum RfField : uint8_t {
  RfMode = 1, RfProtocol, RfFirstChannel, RfLastChannel, RfReceiverId,
  RfFailsafe, RfPpmLength, RfPpmDelay, RfPpmPolarity, RfSbusRate,
  RfSbusInversion, RfCrsfBaud, RfCrsfArming, RfCrsfSwitch, RfGhostRaw,
  RfR9mPower, RfInternalBaud,
  RfFieldCount
};
// Setup uses this route only for lower cursors. Reserve its last block
// for trainer queries while keeping the existing Anchor browse envelope.
constexpr uint16_t TrainerBrowseRoute = 0x9f00;
constexpr uint8_t TrainerEditMarker = 0x32;
constexpr unsigned TrainerSpec = 0x10, TrainerModes = 0x40;
static_assert(MIXSRC_LAST_TRIM < 0x100 && MAX_TRAINER_CHANNELS <= 16);
enum TrainerField : uint8_t {
  TrainerModeField = 1, TrainerFirstChannel, TrainerLastChannel, TrainerFrameLength,
  TrainerPulseDelay, TrainerPolarity, TrainerFieldCount
};

constexpr uint16_t MetadataRoute = 0x0400;
constexpr uint16_t JoystickRoute = 0x0200;
constexpr uint16_t JoystickRouteMask = 0xfe00;
constexpr unsigned JoystickChannel = 0x100, JoystickRowsPerChannel = 8;
constexpr uint8_t JoystickEditMarker = 0x34;
constexpr unsigned MetadataImages = 256;
constexpr unsigned MetadataLimit = 1024;
constexpr uint8_t MetadataEditMarker = 0x33;
constexpr unsigned MetadataNameParts = (LEN_MODEL_NAME + 1) / 2;
constexpr unsigned MetadataLabel = 0x20, MetadataImage = 0x21;

constexpr uint8_t SetupEditMarker = 0x30;
constexpr unsigned SetupThrottle = 0x100, SetupTrims = 0x200, SetupWarnings = 0x300;
constexpr unsigned SetupSwitches = 0x320, SetupPots = 0x380;
constexpr unsigned SetupTraceChoices = 0x400, SetupTrimChoices = 0x600, SetupOther = 0x6b0, SetupFeatures = 0x6e0;
static_assert(MAX_SWITCHES <= SetupPots - SetupSwitches && MAX_POTS <= SetupTraceChoices - SetupPots);
static_assert(MIXSRC_LAST_CH < SetupTrimChoices - SetupTraceChoices);
static_assert(MIXSRC_LAST_TRIM < SetupOther - SetupTrimChoices);
static_assert(MAX_ANALOG_INPUTS + 1 <= SetupFeatures - SetupOther);
enum SetupField : uint8_t {
  ThrottleReverse = 1, ThrottleTrace, ThrottleTrim, ThrottleTrimSource,
  TrimIncrement, ExtendedTrims, TrimDisplay, HatsSetting,
  DisplayChecklist, InteractiveChecklist, ThrottleWarning, CustomThrottleWarning,
  ThrottleWarningPosition, SwitchWarning, PotWarningMode, PotWarning,
  FeatureThemes, FeatureGlobalFunctions, FeatureTrainer,
  FeatureHeli, FeatureFlightModes, FeatureGlobalVariables, FeatureCurves,
  FeatureLogicalSwitches, FeatureSpecialFunctions, FeatureLuaScripts,
  FeatureTelemetry, JitterFilter, CenterBeep, ResetTrims
};
static_assert(ResetTrims < 32);
enum SetupKind : uint8_t { SetupChoice, SetupSource, SetupNumber, SetupReadOnly, SetupAction };
constexpr uint8_t TimerEditMarker = 0x50;
constexpr unsigned TimerNameParts = (LEN_TIMER_NAME + 1) / 2;
enum TimerField : uint8_t {
  TimerMode = 1, TimerSwitch, TimerStart, TimerDirection, TimerMinuteBeep,
  TimerCountdown, TimerCountdownStart, TimerPersistence, TimerName
};
static_assert(TIMERS <= 3 && SWSRC_LAST < 0x0200 && TimerName + TimerNameParts <= 16);
constexpr uint8_t FlightEditMarker = 0x60;
constexpr uint32_t FlightRevisionMask = 0x3ffffu;
constexpr int FlightSwitch = 1, FlightFadeIn = 2, FlightFadeOut = 3;
constexpr int FlightTrimMode = 8, FlightTrimValue = 16, FlightName = 32;
constexpr unsigned FlightNameParts = (LEN_FLIGHT_MODE_NAME + 1) / 2;
static_assert(MAX_FLIGHT_MODES <= 16 && MAX_TRIMS <= 8);

constexpr uint16_t SpecialChoiceQuery = 0x4000;
constexpr uint16_t SpecialFileQuery = 0xc000;
constexpr uint16_t SpecialChoiceIndex = 0x01ff;
constexpr uint8_t SpecialEdit = 0xf0;
constexpr int SpecialLogMinimum = 1;
constexpr int SpecialLogMaximum = 255;
constexpr int SpecialLogDefault = 10;
constexpr uint32_t SpecialRevisionMask = 0x3ffffu;
static_assert(MAX_SPECIAL_FUNCTIONS <= 64);

enum SpecialField : uint8_t {
  SpecialTrigger = 1, SpecialAction, SpecialValue, SpecialIndex, SpecialMode,
  SpecialRepeat, SpecialEnabled
};
enum SpecialKind : uint8_t {
  SpecialSource = 1, SpecialSwitch, SpecialNumber, SpecialSeconds, SpecialSelect = 7, SpecialFile
};
enum SpecialChoices : uint8_t {
  SpecialActions, SpecialSwitches, SpecialInvertedSwitches, SpecialSources,
  SpecialParameters, SpecialIndices, SpecialModes, SpecialRepeats
};

int specialFocus = -1;
uint32_t specialFocusRevision = 0;
struct SpecialFilePage {
  char names[RowsPerRead][LEN_FUNCTION_NAME + 1] = {};
  uint16_t generation = 0;
  uint16_t next = 0;
  unsigned count = 0;
  bool more = false;
};
SpecialFilePage specialFiles;

constexpr uint16_t LogicalChoiceQuery = 0x4000;
constexpr uint16_t LogicalChoiceIndex = 0x03ff;
constexpr uint8_t LogicalEdit = 0xa0;
constexpr uint32_t LogicalRevisionMask = 0x7ffffu;
static_assert(MAX_LOGICAL_SWITCHES <= 64);

enum LogicalField : uint8_t {
  LogicalFunction = 1, LogicalV1, LogicalV2, LogicalV3, LogicalAnd,
  LogicalDuration, LogicalDelay, LogicalPersistent
};
enum LogicalKind : uint8_t { LogicalSource = 1, LogicalSwitch, LogicalNumber, LogicalTime, LogicalEdgeEnd, LogicalToggle };
enum LogicalChoices : uint8_t { LogicalFunctions, LogicalSources, LogicalSwitchesPositive, LogicalSwitchesNegative };

uint8_t ruleLivePage = 0;
uint32_t ruleLiveModel = 0;
tmr10ms_t ruleLiveSent = 0;
constexpr uint8_t CurveEditMarker = 0xc0;
constexpr uint8_t CurveEditMask = 0x1f;
constexpr uint8_t CurvePointX = 0x20;
constexpr uint8_t CurveShapeType = 0x40;
constexpr uint8_t CurvePointCount = 0x41;
constexpr uint8_t CurveSmooth = 0x42;
constexpr unsigned CurveSamples = 49;
static_assert(MAX_CURVES <= CurveEditMask + 1);
constexpr uint16_t SensorAddQuery = 0x80ff;
constexpr uint16_t SensorChoiceQuery = 0x4000;
constexpr char sensorLabelAlphabet[] =
    " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-";

enum SensorField : uint8_t {
  SensorCreate = 1, SensorType, SensorFormula, SensorUnit, SensorPrecision,
  SensorRatio, SensorOffset, SensorLogs, SensorAutoOffset, SensorFilter,
  SensorPositive, SensorPersistent, SensorSource1, SensorSource2,
  SensorSource3, SensorSource4, SensorId, SensorInstance, SensorCell,
  SensorDelete, SensorName
};
enum SensorChoices : uint8_t { Formulas, Units, Arithmetic, Cells, Gps, Altitude, SingleSensor, CellIndex };

int sensorFocus = -1;
uint32_t sensorFocusRevision = 0;
unsigned sensorLiveFirst = 0, sensorLiveEnd = 0, sensorLiveNext = 0;
char sensorModelFile[LEN_MODEL_FILENAME + 1] = {};
tmr10ms_t sensorLiveSent = 0;
static_assert(MAX_TELEMETRY_SENSORS <= 128 && TELEM_LABEL_LEN == 4);

enum OutputField : uint8_t { Minimum = 1, Maximum, Subtrim, Reverse };

enum MixField : uint8_t {
  Source = 1, Switch, CurveType, CurveValue, Multiplex, FlightModes, Trim, Warning,
  DelayPrecision, DelayUp, DelayDown, SlowPrecision, SlowUp, SlowDown,
  WeightSource, OffsetSource, CurveSource, MixNameBegin, MixNameMiddle, MixNameEnd
};

int previewSlot = -1;
uint8_t previewPage = 0;
char previewFile[LEN_MODEL_FILENAME + 1] = {};
tmr10ms_t previewSent = 0;

// Length-prefixed fields retain EdgeTX's labels, while the phone chooses the layout.
struct Row {
  uint8_t bytes[240];
  uint8_t length = 0;

  void add(const char* value, size_t limit = 21)
  {
    const size_t capacity = sizeof(bytes) - length;
    if (!capacity) return;
    size_t n = strnlen(value, std::min(limit, capacity - 1));
    size_t lead = n;
    while (lead && (uint8_t(value[lead - 1]) & 0xc0) == 0x80) --lead;
    if (lead) {
      const auto byte = uint8_t(value[lead - 1]);
      const unsigned span = byte >= 0xf0 ? 4 : byte >= 0xe0 ? 3 : byte >= 0xc0 ? 2 : 1;
      if (n - lead + 1 < span) n = lead - 1;
    }
    bytes[length++] = n;
    memcpy(bytes + length, value, n);
    length += n;
  }

  void signedNumber(int value)
  {
    char text[12];
    snprintf(text, sizeof(text), "%d", value);
    add(text);
  }

  void number(unsigned value)
  {
    char text[12];
    snprintf(text, sizeof(text), "%u", value);
    add(text);
  }
};

struct Browse {
  uint8_t token = 0;
  uint8_t page = 0;
  uint8_t count = 0;
  uint8_t position = 0;
  uint8_t status = 0;
  uint16_t next = 0;
  char activeFile[LEN_MODEL_FILENAME + 1] = {};
  tmr10ms_t started = 0;
  Row row;
  uint16_t mixQuery = 0;
  uint16_t sensorQuery = 0;
  uint16_t logicalQuery = 0;
  uint16_t specialQuery = 0;
  uint16_t switchQuery = 0;
  uint16_t first = 0;
};

Browse browse;

constexpr bool isInputPercent(int value) { return value >= -100 && value <= 100; }

struct MixerExclusion {
  MixerExclusion() { mixerTaskLock(); }
  ~MixerExclusion() { mixerTaskUnlock(); }
};

SourceNumVal sourceNumber(uint16_t raw)
{
  SourceNumVal value;
  value.rawValue = raw;
  return value;
}

uint16_t choiceId(int value)
{
  return abs(value) | (value < 0 ? InvertedChoice : 0);
}

int choiceValue(uint16_t id)
{
  const int value = id & ChoiceIndexMask;
  return id & InvertedChoice ? -value : value;
}

constexpr int KeepInputPercent = 127;
constexpr int KeepMixPercent = 511;
constexpr uint8_t MixEditFlag = 0x80;
constexpr uint8_t MixSlotMask = 0x3f;
constexpr uint32_t MixRevisionMask = 0x0fffffffu;
static_assert(MAX_MIXERS <= MixSlotMask + 1);
static_assert(MAX_EXPOS <= MixEditFlag);

template <typename Line>
uint32_t rowRevision(const Line& line, uint8_t index)
{
  // Changes to the active filename, slot or line invalidate a phone snapshot.
  uint32_t revision = (2166136261u ^ index) * 16777619u;
  for (char byte : g_eeGeneral.currModelFilename)
    revision = (revision ^ uint8_t(byte)) * 16777619u;
  const auto* bytes = reinterpret_cast<const uint8_t*>(&line);
  for (unsigned i = 0; i < sizeof(line); ++i)
    revision = (revision ^ bytes[i]) * 16777619u;
  return revision;
}

bool modelMayBeLive()
{
  if (TELEMETRY_STREAMING()) return true;
  for (unsigned module = 0; module < NUM_MODULES; ++module) {
    if (moduleState[module].mode == MODULE_MODE_BIND ||
        moduleState[module].mode == MODULE_MODE_RANGECHECK) return true;
  }
  return false;
}

enum EditResult : uint8_t { Applied, Stale, Invalid, Live, SaveFailed, StorageUnavailable };

template <typename Line>
EditResult applyLineEdit(Line& line, bool available, uint8_t index, uint32_t revision,
                         uint32_t mask, int weight, int offset, int keep, bool& changed)
{
  if (!available || (rowRevision(line, index) & mask) != revision) return Stale;
  if ((weight != keep && sourceNumber(line.weight).isSource) ||
      (offset != keep && sourceNumber(line.offset).isSource)) return Invalid;
  if (weight != keep && weight != sourceNumber(line.weight).value) {
    line.weight = makeSourceNumVal(weight);
    changed = true;
  }
  if (offset != keep && offset != sourceNumber(line.offset).value) {
    line.offset = makeSourceNumVal(offset);
    changed = true;
  }
  return Applied;
}

bool mixHasMultiplex(unsigned index, const MixData& line)
{
  return index > 0 && mixAddress(index - 1)->destCh == line.destCh;
}

unsigned maxMixCurveType()
{
  return modelCurvesEnabled() ? CURVE_REF_CUSTOM : CURVE_REF_FUNC;
}

unsigned mixFlightModeMask()
{
  return modelFMEnabled() ? (1u << MAX_FLIGHT_MODES) - 1 : 0;
}

bool mixChoiceAvailable(uint16_t id, bool switches)
{
  if (id & ~(ChoiceIndexMask | InvertedChoice)) return false;
  const int value = choiceValue(id);
  if (switches)
    return value >= SWSRC_FIRST_IN_MIXES && value <= SWSRC_LAST_IN_MIXES &&
           isSwitchAvailableInMixes(value);
  return abs(value) >= MIXSRC_FIRST && abs(value) <= MIXSRC_LAST && isSourceAvailable(value);
}

constexpr uint8_t InputFieldFlag = 0x80;
constexpr uint16_t DetailedEditorSpec = 0x0100;
constexpr uint16_t TelemetrySourceChoices = 0x1000;
constexpr uint16_t LinkedSourceChoices = 0x0800;
static_assert(unsigned(INPUTSRC_LAST) < LinkedSourceChoices);
static_assert(MAX_EXPOS <= MixSlotMask + 1);
enum InputField : uint8_t {
  InputSource = 1, InputSwitch, InputSide, InputTrim, InputFlightModes,
  InputCurveType, InputCurveValue, InputCurveSource, InputTelemetryScale,
  InputNameBegin, InputNameMiddle, InputNameEnd, LineNameBegin, LineNameMiddle, LineNameEnd
};

static_assert(LEN_INPUT_NAME <= 6 && LEN_EXPOMIX_NAME <= 6);

uint32_t inputNameRevision(const ExpoData& line, uint8_t index)
{
  uint32_t revision = rowRevision(line, index);
  for (const char ch : g_model.inputNames[line.chn])
    revision = (revision ^ uint8_t(ch)) * 16777619u;
  return revision & 0xffffffu;
}

int inputTelemetrySensor(const ExpoData& line)
{
  const int source = abs(line.srcRaw);
  return source >= MIXSRC_FIRST_TELEM && source <= MIXSRC_LAST_TELEM
      ? (source - MIXSRC_FIRST_TELEM) / 3 : -1;
}

int inputTelemetryScaleMax(const ExpoData& line)
{
  constexpr int maxStoredScale = (1 << 14) - 1;  // ExpoData::scale
  return std::min<int>(maxTelemValue(abs(line.srcRaw) - MIXSRC_FIRST_TELEM + 1), maxStoredScale);
}

bool inputNameField(InputField field)
{
  return field >= InputNameBegin && field <= LineNameEnd;
}

bool inputNameStage(InputField field)
{
  return inputNameField(field) && field != InputNameEnd && field != LineNameEnd;
}

uint8_t applyLineName(char* name, unsigned limit, uint8_t slot, uint8_t command,
                      unsigned part, uint16_t value, uint32_t revision, unsigned parts = 3)
{
  static struct {
    char text[2 * FlightNameParts > 6 ? 2 * FlightNameParts : 6];
    uint32_t revision;
    tmr10ms_t started;
    uint8_t slot;
    uint8_t next;
  } draft{};
  const auto now = get_tmr10ms();
  if (part == 0) {
    memset(draft.text, 0, sizeof(draft.text));
    draft.revision = revision;
    draft.started = now;
    draft.slot = slot;
  } else if (command != draft.next || slot != draft.slot || revision != draft.revision ||
             tmr10ms_t(now - draft.started) > 500) {
    return Stale;
  }
  draft.text[part * 2] = value & 0xff;
  draft.text[part * 2 + 1] = value >> 8;
  if (part + 1 < parts) {
    draft.next = command + 1;
    return Applied;
  }
  draft.next = 0;
  bool ended = false;
  for (unsigned i = 0; i < sizeof(draft.text); ++i) {
    const auto ch = uint8_t(draft.text[i]);
    if (!ch) ended = true;
    else if (ended || i >= limit || ch < ' ' || ch > '~') return Invalid;
  }
  while (limit > 0 && (draft.text[limit - 1] == ' ' || !draft.text[limit - 1])) {
    name[--limit] = 0;
  }
  memcpy(name, draft.text, limit);
  return Applied;
}

bool editorSourceAvailable(uint16_t id, unsigned first)
{
  if (id & ~(ChoiceIndexMask | InvertedChoice)) return false;
  const int source = choiceValue(id);
  return unsigned(abs(source)) >= first && abs(source) <= INPUTSRC_LAST && isSourceAvailable(source);
}

bool setEditorCurve(CurveRef& curve, unsigned field, uint16_t value)
{
  const auto signedValue = int16_t(value);
  switch (field) {
    case CurveType:
      if (value > maxMixCurveType()) return false;
      if (curve.type != value) {
        curve.type = value;
        curve.value = 0;
      }
      return true;
    case CurveValue:
      if (sourceNumber(curve.value).isSource) return false;
      if (curve.type == CURVE_REF_CUSTOM) {
        if (!modelCurvesEnabled() || signedValue < -MAX_CURVES || signedValue > MAX_CURVES) return false;
      } else if (curve.type == CURVE_REF_FUNC) {
        if (value >= CURVE_BASE) return false;
      } else if (signedValue < -100 || signedValue > 100) return false;
      curve.value = makeSourceNumVal(signedValue);
      return true;
    case CurveSource:
      if (curve.type > CURVE_REF_EXPO) return false;
      if (value && !editorSourceAvailable(value, MIXSRC_FIRST)) return false;
      if (value) curve.value = makeSourceNumVal(choiceValue(value), true);
      else if (sourceNumber(curve.value).isSource) curve.value = 0;
      return true;
  }
  return false;
}

bool inputChoiceAvailable(uint16_t id, bool switches)
{
  return switches ? id != InvertedChoice && mixChoiceAvailable(id, true)
                  : editorSourceAvailable(id, INPUTSRC_FIRST);
}

bool inputTrimAvailable(const ExpoData& line, int8_t trim)
{
  if (trim == TRIM_ON) return abs(line.srcRaw) <= MIXSRC_LAST_STICK;
  return trim == TRIM_OFF || (trim < TRIM_ON && trim >= -int(keysGetMaxTrims()));
}

bool setInputField(ExpoData& line, InputField field, uint16_t value)
{
  switch (field) {
    case InputSource:
      if (!inputChoiceAvailable(value, false)) return false;
      line.srcRaw = choiceValue(value);
      if (!inputTrimAvailable(line, line.trimSource)) line.trimSource = TRIM_OFF;
      return true;
    case InputSwitch:
      if (!inputChoiceAvailable(value, true)) return false;
      line.swtch = choiceValue(value);
      return true;
    case InputSide:
      if (value < 1 || value > 3) return false;
      line.mode = value;
      return true;
    case InputTrim: {
      const int trim = int16_t(value);
      if (trim < INT8_MIN || trim > INT8_MAX || !inputTrimAvailable(line, trim)) return false;
      line.trimSource = trim;
      return true;
    }
    case InputFlightModes:
      if (!mixFlightModeMask() || (value & ~mixFlightModeMask())) return false;
      line.flightModes = (line.flightModes & ~mixFlightModeMask()) | value;
      return true;
    case InputCurveType: return setEditorCurve(line.curve, CurveType, value);
    case InputCurveValue: return setEditorCurve(line.curve, CurveValue, value);
    case InputCurveSource: return setEditorCurve(line.curve, CurveSource, value);
    case InputTelemetryScale:
      if (inputTelemetrySensor(line) < 0 || value > inputTelemetryScaleMax(line)) return false;
      line.scale = value;
      return true;
    default: return false;
  }
}

uint8_t applyInputFieldEdit(const uint8_t (&request)[7])
{
  const uint8_t index = request[0] & MixSlotMask;
  const uint16_t value = uint16_t(request[2]) | (uint16_t(request[3]) << 8);
  const uint32_t revision = uint32_t(request[4]) | (uint32_t(request[5]) << 8) |
                            (uint32_t(request[6]) << 16);
  {
    MixerExclusion lock;
    if (modelMayBeLive()) return Live;
    auto& line = *expoAddress(index);
    const auto field = InputField(request[1] & ~InputFieldFlag);
    if (!EXPO_VALID(&line)) return Stale;
    if (inputNameField(field)) {
      if (inputNameRevision(line, index) != revision) return Stale;
      const bool group = field <= InputNameEnd;
      const auto begin = group ? InputNameBegin : LineNameBegin;
      const auto part = unsigned(field - begin);
      auto* name = group ? g_model.inputNames[line.chn] : line.name;
      const auto limit = group ? LEN_INPUT_NAME : LEN_EXPOMIX_NAME;
      const auto result = applyLineName(name, limit, index, request[1], part, value, revision);
      if (result == Applied && part == 2 && inputNameRevision(line, index) != revision)
        storageDirty(EE_MODEL);
      return result;
    }
    if ((rowRevision(line, index) & 0xffffff) != revision) return Stale;
    if (!setInputField(line, field, value)) return Invalid;
    if ((rowRevision(line, index) & 0xffffff) == revision) return Applied;
  }
  storageDirty(EE_MODEL);
  return Applied;
}

bool setMixField(MixData& line, unsigned index, MixField field, uint16_t value)
{
  switch (field) {
    case Source:
      if (value && !mixChoiceAvailable(value, false)) return false;
      line.srcRaw = choiceValue(value);
      return true;
    case Switch:
      if (!mixChoiceAvailable(value, true) || (value == InvertedChoice)) return false;
      line.swtch = choiceValue(value);
      return true;
    case WeightSource:
    case OffsetSource: {
      uint16_t target = field == WeightSource ? line.weight : line.offset;
      if (!value) {
        if (sourceNumber(target).isSource) target = 0;
      } else {
        if (!editorSourceAvailable(value, MIXSRC_FIRST)) return false;
        target = makeSourceNumVal(choiceValue(value), true);
      }
      if (field == WeightSource) line.weight = target;
      else line.offset = target;
      return true;
    }
    case CurveType:
    case CurveValue:
    case CurveSource:
      return setEditorCurve(line.curve, field, value);
    case Multiplex:
      if (!mixHasMultiplex(index, line) || value > 2) return false;
      line.mltpx = value;
      return true;
    case FlightModes:
      if (!mixFlightModeMask() || (value & ~mixFlightModeMask())) return false;
      line.flightModes = (line.flightModes & ~mixFlightModeMask()) | value;
      return true;
    case Trim:
      if (value > 1) return false;
      line.carryTrim = !value;
      return true;
    case Warning:
      if (value > 3) return false;
      line.mixWarn = value;
      return true;
    case DelayPrecision:
      if (value > 1) return false;
      line.delayPrec = value;
      return true;
    case SlowPrecision:
      if (value > 1) return false;
      line.speedPrec = value;
      return true;
    case DelayUp:
    case DelayDown:
    case SlowUp:
    case SlowDown:
      if (value > DELAY_MAX) return false;
      if (field == DelayUp) line.delayUp = value;
      else if (field == DelayDown) line.delayDown = value;
      else if (field == SlowUp) line.speedUp = value;
      else line.speedDown = value;
      return true;
    default: return false;
  }
}

bool mixLineExists(MixData& line)
{
  return !is_memclear(&line, sizeof(line));
}

uint8_t applyMixFieldEdit(const uint8_t (&request)[7])
{
  const uint8_t index = request[0] & MixSlotMask;
  const uint16_t value = uint16_t(request[2]) | (uint16_t(request[3]) << 8);
  const uint32_t revision = uint32_t(request[4]) | (uint32_t(request[5]) << 8) |
                            (uint32_t(request[6]) << 16);
  bool changed;
  {
    MixerExclusion lock;
    if (modelMayBeLive()) return Live;
    if (index >= MAX_MIXERS) return Stale;
    auto& line = *mixAddress(index);
    const auto original = rowRevision(line, index);
    if (!mixLineExists(line) || (original & 0xffffff) != revision) return Stale;
    auto updated = line;
    const auto field = MixField(request[1]);
    if (field >= MixNameBegin && field <= MixNameEnd) {
      const auto result = applyLineName(updated.name, sizeof(updated.name), index, request[1],
                                        field - MixNameBegin, value, revision);
      if (result != Applied) return result;
    } else if (!setMixField(updated, index, field, value)) {
      return Invalid;
    }
    if (!mixLineExists(updated)) return Invalid;
    changed = original != rowRevision(updated, index);
    if (changed) line = updated;
  }
  if (changed) storageDirty(EE_MODEL);
  return Applied;
}

static LimitNumVal outputLimit(uint16_t raw)
{
  LimitNumVal result{};
  result.rawValue = raw;
  return result;
}

uint32_t outputRevision(const LimitData& output, uint8_t index)
{
  return ((rowRevision(output, index) ^ unsigned(g_model.extendedLimits)) * 16777619u) & 0xffffffu;
}

uint8_t applyOutputFieldEdit(const uint8_t (&request)[7])
{
  const auto index = request[0] & MixSlotMask;
  const int value = int16_t(uint16_t(request[2]) | (uint16_t(request[3]) << 8));
  const uint32_t revision = uint32_t(request[4]) | (uint32_t(request[5]) << 8) |
                            (uint32_t(request[6]) << 16);
  bool changed;
  {
    MixerExclusion lock;
    if (modelMayBeLive()) return Live;
    if (index >= MAX_OUTPUT_CHANNELS) return Stale;
    auto& output = *limitAddress(index);
    if (outputRevision(output, index) != revision) return Stale;
    const int limit = outputEndpointLimit(g_model.extendedLimits);
    switch (OutputField(request[1])) {
      case Minimum:
        if (outputLimit(output.min).isSource || value < -limit || value > 0) return Invalid;
        output.min = makeLimitNumVal(value + LIMIT_STD_MAX);
        break;
      case Maximum:
        if (outputLimit(output.max).isSource || value < 0 || value > limit) return Invalid;
        output.max = makeLimitNumVal(value - LIMIT_STD_MAX);
        break;
      case Subtrim:
        if (outputLimit(output.offset).isSource || value < -LIMIT_STD_MAX || value > LIMIT_STD_MAX) return Invalid;
        output.offset = makeLimitNumVal(value);
        break;
      case Reverse:
        if (value < 0 || value > 1) return Invalid;
        output.revert = value;
        break;
      default: return Invalid;
    }
    changed = revision != outputRevision(output, index);
  }
  if (changed) storageDirty(EE_MODEL);
  return Applied;
}

uint32_t sensorFlags(const TelemetrySensor& sensor)
{
  uint32_t flags = 0;
  const auto add = [&](SensorField field) { flags |= 1u << field; };
  const bool calc = sensor.type == TELEM_TYPE_CALCULATED;
  const bool config = sensor.isConfigurable();
  if (!sensor.isAvailable()) return 1u << SensorCreate;
  add(SensorName);
  add(SensorType);
  add(SensorLogs);
  add(SensorDelete);
  if (calc) {
    add(SensorFormula);
    add(SensorPersistent);
    if (sensor.formula <= TELEM_FORMULA_MULTIPLY && sensor.unit < UNIT_FIRST_VIRTUAL) {
      add(SensorSource1);
      add(SensorSource2);
      if (sensor.formula != TELEM_FORMULA_MULTIPLY) {
        add(SensorSource3);
        add(SensorSource4);
      }
    } else if (sensor.formula >= TELEM_FORMULA_TOTALIZE) {
      add(SensorSource1);
      if (sensor.formula == TELEM_FORMULA_CELL) add(SensorCell);
      if (sensor.formula == TELEM_FORMULA_DIST) add(SensorSource2);
    }
  } else {
    add(SensorId);
    add(SensorInstance);
    if (sensor.unit < UNIT_FIRST_VIRTUAL) add(SensorRatio);
    if (sensor.unit != UNIT_GPS && sensor.unit != UNIT_DATETIME && sensor.unit != UNIT_CELLS)
      add(SensorOffset);
  }
  if (config || (calc && sensor.formula == TELEM_FORMULA_DIST)) add(SensorUnit);
  if (sensor.isPrecConfigurable()) add(SensorPrecision);
  if (config) {
    add(SensorFilter);
    add(SensorPositive);
    if (sensor.unit != UNIT_RPMS) add(SensorAutoOffset);
  }
  return flags;
}

SensorChoices sensorSourceKind(const TelemetrySensor& sensor, unsigned parameter)
{
  switch (sensor.formula) {
    case TELEM_FORMULA_CELL: return Cells;
    case TELEM_FORMULA_DIST: return parameter == 0 ? Gps : Altitude;
    case TELEM_FORMULA_TOTALIZE:
    case TELEM_FORMULA_CONSUMPTION: return SingleSensor;
    default: return Arithmetic;
  }
}

int sensorSource(const TelemetrySensor& sensor, unsigned parameter)
{
  switch (sensorSourceKind(sensor, parameter)) {
    case Cells: return sensor.cell.source;
    case Gps: return sensor.dist.gps;
    case Altitude: return sensor.dist.alt;
    case SingleSensor: return sensor.consumption.source;
    default: return sensor.calc.sources[parameter];
  }
}

bool sensorWouldCycle(unsigned index, unsigned dependency)
{
  // Follow configured sensor references with a bounded work list. GVars
  // terminate a branch and each sensor is queued only once.
  bool visited[MAX_TELEMETRY_SENSORS] = {};
  uint8_t pending[MAX_TELEMETRY_SENSORS];
  unsigned count = 0;
  auto queue = [&](int source) {
    const auto id = unsigned(abs(source));
    if (id && id <= MAX_TELEMETRY_SENSORS && !visited[id - 1]) {
      visited[id - 1] = true;
      pending[count++] = id - 1;
    }
  };
  queue(dependency + 1);
  while (count) {
    const auto next = pending[--count];
    if (next == index) return true;
    const auto& sensor = g_model.telemetrySensors[next];
    if (sensor.type != TELEM_TYPE_CALCULATED || !sensor.isAvailable()) continue;
    const auto flags = sensorFlags(sensor);
    for (unsigned i = 0; i < 4; ++i)
      if (flags & (1u << (SensorSource1 + i))) queue(sensorSource(sensor, i));
  }
  return false;
}

bool validSensorSource(unsigned index, SensorChoices kind, int source)
{
  if (source == 0) return true;
  if (source < -127 || source > 127 || (source < 0 && kind != Arithmetic)) return false;
  if (unsigned(abs(source)) > MAX_TELEMETRY_SENSORS)
    return false;
  const int id = abs(source);
  if (!isSensorAvailable(id) || sensorWouldCycle(index, id - 1)) return false;
  switch (kind) {
    case Cells: return isCellsSensor(id);
    case Gps: return isGPSSensor(id);
    case Altitude: return isAltSensor(id);
    default: return true;
  }
}

uint8_t applySensorFieldEdit(const uint8_t (&request)[7])
{
  const auto index = unsigned(request[0] & MixSlotMask) | ((request[1] & 0x80u) >> 1);
  const auto field = SensorField(request[1] & 0x1f);
  const auto value = uint16_t(request[2]) | (uint16_t(request[3]) << 8);
  const uint32_t revision = uint32_t(request[4]) | (uint32_t(request[5]) << 8) |
                            (uint32_t(request[6]) << 16);
  if (index >= MAX_TELEMETRY_SENSORS || field < SensorCreate || field > SensorName) return Invalid;
  {
    MixerExclusion lock;
    if (modelMayBeLive()) return Live;
    auto& sensor = g_model.telemetrySensors[index];
    const auto version = rowRevision(sensor, index) & 0xffffffu;
    if (field == SensorName) {
      // Four six-bit characters use one byte of the normal revision field.
      // Pair the short revision with the full snapshot from the open editor.
      if (sensorFocus != int(index) || sensorFocusRevision != version ||
          uint16_t(revision >> 8) != uint16_t(version)) return Stale;
    } else if (version != revision) return Stale;
    if (!(sensorFlags(sensor) & (1u << field))) return Invalid;
    bool clearReading = false;
    switch (field) {
      case SensorCreate:
        sensor = {};
        sensor.init("Calc");
        sensor.type = TELEM_TYPE_CALCULATED;
        clearReading = true;
        break;
      case SensorName: {
        uint32_t label = value | ((revision & 0xff) << 16);
        if (!label) return Invalid;
        for (char& ch : sensor.label) {
          ch = sensorLabelAlphabet[label & 63];
          label >>= 6;
        }
        break;
      }
      case SensorType:
        if (value > TELEM_TYPE_CALCULATED) return Invalid;
        if (value == sensor.type) return Applied;
        sensor.type = value;
        sensor.id = 0;
        sensor.instance = 0;
        sensor.param = 0;
        if (value == TELEM_TYPE_CALCULATED) sensor.filter = sensor.autoOffset = 0;
        clearReading = true;
        break;
      case SensorFormula:
        if (value > TELEM_FORMULA_LAST) return Invalid;
        if (value == sensor.formula) return Applied;
        sensor.formula = value;
        sensor.param = 0;
        if (value == TELEM_FORMULA_CELL) {
          sensor.unit = UNIT_VOLTS;
          sensor.prec = 2;
        } else if (value == TELEM_FORMULA_DIST || value == TELEM_FORMULA_CONSUMPTION) {
          sensor.unit = value == TELEM_FORMULA_DIST ? UNIT_DIST : UNIT_MAH;
          sensor.prec = 0;
        }
        clearReading = true;
        break;
      case SensorUnit:
        if (value > UNIT_MAX) return Invalid;
        sensor.unit = value;
        if (value == UNIT_FAHRENHEIT) sensor.prec = 0;
        clearReading = true;
        break;
      case SensorPrecision:
        if (value > 2) return Invalid;
        sensor.prec = value;
        clearReading = true;
        break;
      case SensorRatio:
        if (value > MIXSRC_MAX_VALUE || (!value && sensor.unit == UNIT_RPMS)) return Invalid;
        sensor.custom.ratio = value;
        clearReading = true;
        break;
      case SensorOffset:
        if (int16_t(value) > MIXSRC_MAX_VALUE ||
            int16_t(value) < (sensor.unit == UNIT_RPMS ? 1 : -MIXSRC_MAX_VALUE)) return Invalid;
        sensor.custom.offset = int16_t(value);
        clearReading = true;
        break;
      case SensorLogs:
      case SensorAutoOffset:
      case SensorFilter:
      case SensorPositive:
      case SensorPersistent:
        if (value > 1) return Invalid;
        if (field == SensorLogs) sensor.logs = value;
        else if (field == SensorAutoOffset) sensor.autoOffset = value;
        else if (field == SensorFilter) sensor.filter = value;
        else if (field == SensorPositive) sensor.onlyPositive = value;
        else {
          sensor.persistent = value;
          if (!value) sensor.persistentValue = 0;
        }
        clearReading = field != SensorLogs && field != SensorPersistent;
        break;
      case SensorSource1:
      case SensorSource2:
      case SensorSource3:
      case SensorSource4: {
        const unsigned parameter = field - SensorSource1;
        const auto kind = sensorSourceKind(sensor, parameter);
        if (!validSensorSource(index, kind, int16_t(value))) return Invalid;
        if (kind == Arithmetic) sensor.calc.sources[parameter] = int16_t(value);
        else if (kind == Cells) sensor.cell.source = value;
        else if (kind == Gps) sensor.dist.gps = value;
        else if (kind == Altitude) sensor.dist.alt = value;
        else sensor.consumption.source = value;
        clearReading = true;
        break;
      }
      case SensorId: sensor.id = value; clearReading = true; break;
      case SensorInstance:
        if (value > 0xff) return Invalid;
        sensor.instance = value;
        clearReading = true;
        break;
      case SensorCell:
        if (value > TELEM_CELL_INDEX_LAST) return Invalid;
        sensor.cell.index = value;
        clearReading = true;
        break;
      case SensorDelete:
        delTelemetryIndex(index);
        return Applied;
    }
    if (clearReading) telemetryItems[index].clear();
  }
  storageDirty(EE_MODEL);
  return Applied;
}

uint32_t activeModelId()
{
  uint32_t hash = 2166136261u;
  for (const char* ch = g_eeGeneral.currModelFilename; *ch; ++ch)
    hash = (hash ^ uint8_t(*ch)) * 16777619u;
  return hash;
}

#if defined(GUI) && defined(COLORLCD)
enum LineCommand : uint8_t { AddLine, DuplicateLine, MoveEarlier, MoveLater, DeleteLine };

uint8_t applyLineCommand(const uint8_t (&request)[7])
{
  if (modelMayBeLive()) return Live;
  const bool mix = request[1] & 8;
  const auto command = LineCommand(request[1] & 7);
  const unsigned slot = request[2];
  const uint32_t revision = uint32_t(request[3]) | (uint32_t(request[4]) << 8) |
                            (uint32_t(request[5]) << 16) | (uint32_t(request[6]) << 24);
  const unsigned capacity = mix ? MAX_MIXERS : MAX_EXPOS;
  const unsigned count = mix ? getMixCount() : getExposCount();
  const auto groupAt = [mix](unsigned index) {
    return mix ? unsigned(mixAddress(index)->destCh) : unsigned(expoAddress(index)->chn);
  };
  const auto validAt = [mix](unsigned index) {
    return mix ? mixLineExists(*mixAddress(index)) : EXPO_VALID(expoAddress(index)) != 0;
  };
  for (unsigned i = 0; i < capacity; ++i)
    if (validAt(i) != (i < count)) return Stale;

  if (command == AddLine) {
    if (revision != activeModelId()) return Stale;
    if (slot >= (mix ? MAX_OUTPUT_CHANNELS : MAX_INPUTS) || count == capacity)
      return Invalid;
    unsigned at = 0;
    while (at < count && groupAt(at) <= slot) ++at;
    if (mix) insertMix(at, slot);
    else insertExpo(at, slot);
    return Applied;
  }

  if (slot >= count) return Stale;
  const auto current = mix ? rowRevision(*mixAddress(slot), slot) & MixRevisionMask
                           : rowRevision(*expoAddress(slot), slot);
  if (current != revision) return Stale;
  const unsigned group = groupAt(slot);
  switch (command) {
    case DuplicateLine:
      if (count == capacity) return Invalid;
      if (mix) copyMix(slot, slot + 1, group);
      else copyExpo(slot, slot + 1, group);
      return Applied;
    case MoveEarlier:
    case MoveLater: {
      const bool earlier = command == MoveEarlier;
      if ((earlier && slot == 0) || (!earlier && slot + 1 == count)) return Invalid;
      const unsigned next = earlier ? slot - 1 : slot + 1;
      if (groupAt(next) != group) return Invalid;
      if (mix) moveMix(slot, earlier);
      else {
        MixerExclusion lock;
        memswap(expoAddress(slot), expoAddress(next), sizeof(ExpoData));
        storageDirty(EE_MODEL);
      }
      return Applied;
    }
    case DeleteLine:
      if (mix) deleteMix(slot);
      else deleteExpo(slot);
      return Applied;
    default:
      return Invalid;
  }
}
#endif

int curveCount(unsigned index)
{
  return 5 + g_model.curves[index].points;
}

bool validCurve(unsigned index)
{
  return index < MAX_CURVES && curveCount(index) >= 2 && curveCount(index) <= MAX_POINTS_PER_CURVE;
}

uint32_t curveRevision(unsigned index)
{
  const auto& curve = g_model.curves[index];
  uint32_t revision = rowRevision(curve, index);
  const auto* points = curveAddress(index);
  const int count = curveCount(index);
  const int size = curve.type == CURVE_TYPE_CUSTOM ? 2 * count - 2 : count;
  for (int i = 0; i < size; ++i)
    revision = (revision ^ uint8_t(points[i])) * 16777619u;
  return revision & 0xffffffu;
}

uint8_t applyCurveEdit(const uint8_t (&request)[7])
{
  const unsigned index = request[1] & CurveEditMask;
  const auto operation = request[2];
  const int value = int8_t(request[3]);
  const uint32_t revision = uint32_t(request[4]) | (uint32_t(request[5]) << 8) |
                            (uint32_t(request[6]) << 16);
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (!modelCurvesEnabled()) return Invalid;
  if (!validCurve(index) || revision != curveRevision(index)) return Stale;
  auto& curve = g_model.curves[index];
  switch (operation) {
    case CurveShapeType:
      return value >= 0 && configureCurve(index, value, curveCount(index)) ? Applied : Invalid;
    case CurvePointCount:
      return value >= 0 && configureCurve(index, curve.type, value) ? Applied : Invalid;
    case CurveSmooth:
      if (value != 0 && value != 1) return Invalid;
      if (curve.smooth != value) {
        curve.smooth = value;
        storageDirty(EE_MODEL);
      }
      return Applied;
    default:
      if (operation >= CurveShapeType) return Invalid;
      return setCurvePoint(index, operation & CurveEditMask, operation & CurvePointX, value)
          ? Applied : Invalid;
  }
}

uint32_t logicalRevision(const LogicalSwitchData& line, unsigned index)
{
  auto copy = line;
  copy.lsState = 0;  // Runtime sticky state is not a configuration change.
  return rowRevision(copy, index) & LogicalRevisionMask;
}

bool logicalSwitchAvailable(int value)
{
  return value >= SWSRC_FIRST_IN_LOGICAL_SWITCHES && value <= SWSRC_LAST_IN_LOGICAL_SWITCHES &&
         isSwitchAvailableInLogicalSwitches(value);
}

struct LogicalDescriptor {
  LogicalKind kind;
  int value;
  int minimum;
  int maximum;
  unsigned decimals;
};

bool logicalFieldDescriptor(LogicalSwitchData line, LogicalField field, LogicalDescriptor& out)
{
  if (line.func == LS_FUNC_NONE || line.func > LS_FUNC_MAX) return false;
  const auto family = lswFamily(line.func);
  const bool boolean = family == LS_FAMILY_BOOL || family == LS_FAMILY_STICKY;
  const auto source = [](int value) { return LogicalDescriptor{LogicalSource, value, 0, 0, 0}; };
  const auto sw = [](int value) { return LogicalDescriptor{LogicalSwitch, value, 0, 0, 0}; };
  const auto timer = [](int value, int first, int last) {
    return LogicalDescriptor{LogicalTime, lswTimerValue(value), lswTimerValue(first), lswTimerValue(last), 1};
  };
  switch (field) {
    case LogicalV1:
      if (boolean || family == LS_FAMILY_EDGE) out = sw(line.v1);
      else if (family == LS_FAMILY_TIMER) out = timer(line.v1, -128, 122);
      else out = source(line.v1);
      return true;
    case LogicalV2:
      if (boolean) out = sw(line.v2);
      else if (family == LS_FAMILY_EDGE) out = timer(line.v2, -129, 122);
      else if (family == LS_FAMILY_TIMER) out = timer(line.v2, -128, 122);
      else if (family == LS_FAMILY_COMP) out = source(line.v2);
      else {
        int16_t minimum = 0, maximum = 0;
        LcdFlags flags = 0;
        const int value = line.v2;
        validateLSV2Range(&line, minimum, maximum, &flags);
        unsigned decimals = (flags & PREC2) == PREC2 ? 2 : (flags & PREC1) ? 1 : 0;
        const int input = abs(line.v1);
        if (input >= MIXSRC_FIRST_TELEM && input <= MIXSRC_LAST_TELEM)
          decimals = g_model.telemetrySensors[(input - MIXSRC_FIRST_TELEM) / 3].prec;
        out = {LogicalNumber, value, minimum, maximum, decimals};
      }
      return true;
    case LogicalV3:
      if (family != LS_FAMILY_EDGE) return false;
      out = {LogicalEdgeEnd, line.v3 <= 0 ? line.v3 : lswTimerValue(line.v2 + line.v3),
             lswTimerValue(line.v2 + 1), lswTimerValue(222), 1};
      return true;
    case LogicalAnd: out = sw(line.andsw); return true;
    case LogicalDuration: out = {LogicalTime, line.duration, 0, MAX_LS_DURATION, 1}; return true;
    case LogicalDelay:
      if (family == LS_FAMILY_EDGE) return false;
      out = {LogicalTime, line.delay, 0, MAX_LS_DELAY, 1};
      return true;
    case LogicalPersistent:
      if (family != LS_FAMILY_STICKY) return false;
      out = {LogicalToggle, int(line.lsPersist), 0, 1, 0};
      return true;
    default: return false;
  }
}

int logicalTimerRaw(int ticks, int start, int end)
{
  // Match the radio's discrete 0.1 s, 0.5 s and 1 s time steps.
  for (int raw = start; raw <= end; ++raw)
    if (lswTimerValue(raw) >= ticks) {
      if (raw > start && ticks - lswTimerValue(raw - 1) < lswTimerValue(raw) - ticks)
        return raw - 1;
      return raw;
    }
  return end;
}

bool setLogicalField(LogicalSwitchData& line, LogicalField field, int value)
{
  if (field == LogicalFunction) {
    if (value < 0 || value > LS_FUNC_MAX) return false;
    if (line.func != value) {
      line.func = value;
      line.v1 = 0;
      line.v2 = value == LS_FUNC_EDGE ? -129 : 0;
      line.v3 = 0;
      line.lsState = 0;
    }
    return true;
  }
  LogicalDescriptor descriptor{};
  if (!logicalFieldDescriptor(line, field, descriptor)) return false;
  if (descriptor.kind == LogicalSource) {
    if (abs(value) > INPUTSRC_LAST || !isSourceAvailable(value)) return false;
  } else if (descriptor.kind == LogicalSwitch) {
    if (!logicalSwitchAvailable(value)) return false;
  } else if (!(field == LogicalV3 && (value == -1 || value == 0)) &&
             (value < descriptor.minimum || value > descriptor.maximum)) return false;

  const auto family = lswFamily(line.func);
  switch (field) {
    case LogicalV1:
      if (family == LS_FAMILY_TIMER) value = logicalTimerRaw(value, -128, 122);
      if (value < -512 || value > 511) return false;
      line.v1 = value;
      if (family == LS_FAMILY_OFS || family == LS_FAMILY_DIFF) {
        int16_t minimum, maximum;
        validateLSV2Range(&line, minimum, maximum, nullptr);
      }
      return true;
    case LogicalV2:
      if (family == LS_FAMILY_TIMER || family == LS_FAMILY_EDGE) {
        value = logicalTimerRaw(value, family == LS_FAMILY_EDGE ? -129 : -128, 122);
        if (family == LS_FAMILY_EDGE && line.v3 > 222 - value) line.v3 = 222 - value;
      }
      line.v2 = value;
      return true;
    case LogicalV3:
      line.v3 = value <= 0 ? value : logicalTimerRaw(value, line.v2 + 1, 222) - line.v2;
      return true;
    case LogicalAnd: line.andsw = value; return true;
    case LogicalDuration: line.duration = value; return true;
    case LogicalDelay: line.delay = value; return true;
    case LogicalPersistent: line.lsPersist = value; return true;
    default: return false;
  }
}

uint8_t applyLogicalEdit(const uint8_t (&request)[7])
{
  const unsigned slot = (request[1] & 0x1f) | ((request[2] & 1u) << 5);
  const auto field = LogicalField((request[2] >> 1) & 0xf);
  const uint32_t revision = uint32_t(request[5]) | (uint32_t(request[6]) << 8) |
                            (uint32_t(request[2] >> 5) << 16);
  const int value = int16_t(uint16_t(request[3]) | uint16_t(request[4]) << 8);
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (!modelLSEnabled()) return Invalid;
  if (slot >= MAX_LOGICAL_SWITCHES) return Stale;
  auto& line = *lswAddress(slot);
  if (revision != logicalRevision(line, slot)) return Stale;
  auto updated = line;
  if (!setLogicalField(updated, field, value)) return Invalid;
  if (memcmp(&updated, &line, sizeof(line))) {
    line = updated;
    storageDirty(EE_MODEL);
  }
  return Applied;
}

struct SpecialDescriptor {
  SpecialKind kind;
  const char* label;
  int value;
  int minimum;
  int maximum;
  unsigned decimals;
};

uint32_t specialRevision(const CustomFunctionData& line, unsigned slot)
{
  return rowRevision(line, slot) & SpecialRevisionMask;
}

bool specialFileFunction(unsigned action)
{
  return action == FUNC_PLAY_TRACK || action == FUNC_BACKGND_MUSIC ||
         action == FUNC_PLAY_SCRIPT || action == FUNC_RGB_LED;
}

bool specialScriptFunction(unsigned action)
{
  return action == FUNC_PLAY_SCRIPT || action == FUNC_RGB_LED;
}

bool specialTriggerAvailable(int value)
{
  return value >= SWSRC_FIRST && value <= SWSRC_LAST &&
         isSwitchAvailable(value, ModelCustomFunctionsContext);
}

bool specialFieldDescriptor(const CustomFunctionData& line, SpecialField field, SpecialDescriptor& out)
{
  const auto action = line.func;
  const auto number = [&](const char* label, int value, int min, int max, unsigned decimals = 0) {
    out = {decimals ? SpecialSeconds : SpecialNumber, label, value, min, max, decimals};
    return true;
  };
  const auto select = [&](const char* label, int value, int min, int max) {
    out = {SpecialSelect, label, value, min, max, 0};
    return true;
  };
  const auto source = [&](int max) {
    out = {SpecialSource, "Source", line.all.val, -max, max, 0};
    return true;
  };
  if (field == SpecialTrigger) {
    out = {SpecialSwitch, "Trigger", line.swtch, SWSRC_FIRST, SWSRC_LAST, 0};
    return true;
  }
  if (!line.swtch) return false;
  if (field == SpecialAction) return select("Action", action, 0, FUNC_MAX - 1);
  if (action >= FUNC_MAX || !isAssignableFunctionAvailable(action, true)) return false;

  if (field == SpecialEnabled) return select("Enabled", line.active, 0, 1);
  if (field == SpecialRepeat) {
    return HAS_REPEAT_PARAM(action) &&
           select("Repeat", line.repeat, specialScriptFunction(action) ? 0 : -1,
                  specialScriptFunction(action) ? 1 : 60 / CFN_PLAY_REPEAT_MUL);
  }
  if (field == SpecialMode)
    return action == FUNC_ADJUST_GVAR &&
           select("Mode", line.all.mode, FUNC_ADJUST_GVAR_CONSTANT, FUNC_ADJUST_GVAR_INCDEC);
  if (field == SpecialIndex) {
    switch (action) {
      case FUNC_OVERRIDE_CHANNEL: return number("Channel", line.all.param + 1, 1, MAX_OUTPUT_CHANNELS);
      case FUNC_SET_TIMER: return timersSetupCount() > 0 && select("Timer", line.all.param, 0, TIMERS - 1);
      case FUNC_ADJUST_GVAR: return select("Global variable", line.all.param, 0, MAX_GVARS - 1);
#if defined(FUNCTION_SWITCHES)
      case FUNC_PUSH_CUST_SWITCH:
        return select("Switch", switchGetSwitchFromCustomIdx(line.all.param), 0, switchGetMaxSwitches() - 1);
#endif
      default: return false;
    }
  }
  if (field != SpecialValue) return false;
  if (specialFileFunction(action)) {
    out = {SpecialFile, "File", 0, 0, 0, 0};
    return true;
  }
  const auto value = line.all.val;
  switch (action) {
    case FUNC_OVERRIDE_CHANNEL: {
      const int max = g_model.extendedLimits ? LIMIT_EXT_PERCENT : LIMIT_STD_PERCENT;
      return number("Value (%)", value, -max, max);
    }
    case FUNC_TRAINER: return select("Controls", line.all.param, 0, adcGetMaxInputs(ADC_INPUT_MAIN) + 1);
    case FUNC_RESET:
      return select("Reset", value, 0, std::max<int>(FUNC_RESET_PARAM_FIRST_TELEM - 1,
                                                    FUNC_RESET_PARAM_FIRST_TELEM + lastUsedTelemetryIndex()));
    case FUNC_VOLUME:
    case FUNC_BACKLIGHT: return source(MIXSRC_LAST_CH);
    case FUNC_PLAY_VALUE: return source(INPUTSRC_LAST);
    case FUNC_PLAY_SOUND: return select("Sound", value, 0, AU_SPECIAL_SOUND_LAST - AU_SPECIAL_SOUND_FIRST - 1);
    case FUNC_SET_TIMER: return timersSetupCount() > 0 && number("Time (s)", value, 0, 9 * 60 * 60 - 1);
    case FUNC_SET_FAILSAFE: return select("Module", value, 0, NUM_MODULES - 1);
    case FUNC_HAPTIC: return number("Pattern", value, 0, 3);
    case FUNC_LOGS:
      return number("Interval (s)", value, SpecialLogMinimum, SpecialLogMaximum, 1);
#if defined(COLORLCD)
    case FUNC_SET_SCREEN:
      return number("Screen", value, 1, ViewMain::instance()->getMainViewsCount());
#endif
#if defined(FUNCTION_SWITCHES)
    case FUNC_PUSH_CUST_SWITCH:
      return number("Interval (s)", value, 0, 255, 1);
#endif
    case FUNC_ADJUST_GVAR: {
      const auto mode = line.all.mode;
      if (mode == FUNC_ADJUST_GVAR_SOURCE || mode == FUNC_ADJUST_GVAR_SOURCERAW) return source(MIXSRC_LAST_CH);
      if (mode == FUNC_ADJUST_GVAR_GVAR) return select("Source variable", value, 0, MAX_GVARS - 1);
      int16_t min = 0, max = 0;
      if (line.all.param >= MAX_GVARS) return false;
      getMixSrcRange(line.all.param + MIXSRC_FIRST_GVAR, min, max, nullptr);
      if (mode == FUNC_ADJUST_GVAR_INCDEC) getGVarIncDecRange(min, max);
      return number(mode == FUNC_ADJUST_GVAR_INCDEC ? "Increment" : "Constant", value, min, max);
    }
    default: return false;
  }
}

bool specialOptionAvailable(const CustomFunctionData& line, SpecialField field, int value)
{
  SpecialDescriptor d{};
  if (!specialFieldDescriptor(line, field, d) || value < d.minimum || value > d.maximum) return false;
  if (field == SpecialTrigger) return specialTriggerAvailable(value);
  if (field == SpecialAction) return isAssignableFunctionAvailable(value, true);
  if (d.kind == SpecialSource) return isSourceAvailable(value);
  if (field == SpecialIndex && line.func == FUNC_SET_TIMER) return isTimerSourceAvailable(value);
#if defined(FUNCTION_SWITCHES)
  if (field == SpecialIndex && line.func == FUNC_PUSH_CUST_SWITCH) return switchIsCustomSwitch(value);
#endif
  if (field == SpecialValue && line.func == FUNC_RESET) return isSourceAvailableInResetSpecialFunction(value);
  if (field == SpecialValue && line.func == FUNC_ADJUST_GVAR && line.all.mode == FUNC_ADJUST_GVAR_GVAR)
    return value != line.all.param;
  return true;
}

void initSpecialAction(CustomFunctionData& line, unsigned action)
{
  line.func = action;
  CFN_RESET(&line);
  line.repeat = 0;
  if (action == FUNC_LOGS) line.all.val = SpecialLogDefault;
  else if (action == FUNC_SET_SCREEN) line.all.val = 1;
  else if (action == FUNC_SET_TIMER) {
    for (unsigned i = 0; i < TIMERS; ++i)
      if (isTimerSourceAvailable(i)) { line.all.param = i; break; }
  }
}

void specialFileFolder(unsigned action, char (&path)[sizeof(SCRIPTS_FUNCS_PATH) + sizeof(SCRIPTS_RGB_PATH)])
{
  if (action == FUNC_PLAY_SCRIPT) strcpy(path, SCRIPTS_FUNCS_PATH);
  else if (action == FUNC_RGB_LED) strcpy(path, SCRIPTS_RGB_PATH);
  else {
    strcpy(path, SOUNDS_PATH);
    memcpy(path + SOUNDS_PATH_LNG_OFS, currentLanguagePack->id, 2);
  }
}

bool specialFileName(FILINFO& fno, const char* expected, char (&name)[LEN_FUNCTION_NAME + 1])
{
  if ((fno.fattrib & (AM_HID | AM_SYS | AM_DIR)) || fno.fname[0] == '.') return false;
  uint8_t len, extLen;
  const auto ext = getFileExtension(fno.fname, 0, 0, &len, &extLen);
  if (!ext || !isExtensionMatching(ext, expected) || len <= extLen || len - extLen > LEN_FUNCTION_NAME)
    return false;
  const auto size = len - extLen;
  memcpy(name, fno.fname, size);
  name[size] = 0;
  return true;
}

void loadSpecialFiles(unsigned action, unsigned start)
{
  specialFiles.count = 0;
  specialFiles.more = false;
  specialFiles.next = start;
  specialFiles.generation = (specialFiles.generation + 1) & 0x7ff;
  if (!sdMounted() || usbPluggedInStorageMode()) return;
  char folder[sizeof(SCRIPTS_FUNCS_PATH) + sizeof(SCRIPTS_RGB_PATH)];
  specialFileFolder(action, folder);
  const auto ext = specialScriptFunction(action) ? SCRIPTS_EXT : SOUNDS_EXT;
  DIR dir;
  if (f_opendir(&dir, folder) != FR_OK) return;
  if (start == 0) {
    specialFiles.names[specialFiles.count++][0] = 0;  // Clear the file selection.
    specialFiles.next = 1;
  }
  FILINFO info;
  unsigned index = 1;
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
    char name[LEN_FUNCTION_NAME + 1];
    if (!specialFileName(info, ext, name)) continue;
    if (index++ < start) continue;
    if (specialFiles.count == RowsPerRead) {
      specialFiles.more = specialFiles.next < 0x0fff;
      break;
    }
    strcpy(specialFiles.names[specialFiles.count++], name);
    ++specialFiles.next;
  }
  f_closedir(&dir);
}

uint8_t applySpecialEdit(const uint8_t (&request)[7])
{
  const unsigned slot = (request[1] & 0xf) | ((request[2] & 3u) << 4);
  const auto field = SpecialField((request[2] >> 2) & 0xf);
  const uint32_t revision = uint32_t(request[5]) | (uint32_t(request[6]) << 8) |
                            (uint32_t(request[2] >> 6) << 16);
  const int value = int16_t(uint16_t(request[3]) | uint16_t(request[4]) << 8);
  if (slot >= MAX_SPECIAL_FUNCTIONS || !modelSFEnabled()) return Invalid;
  auto& line = g_model.customFn[slot];
  char chosen[LEN_FUNCTION_NAME + 1] = {};
  if (field == SpecialValue && specialFileFunction(line.func)) {
    const unsigned token = uint16_t(value);
    const unsigned entry = token & 0xf;
    if (specialFocus != int(slot) || specialFocusRevision != revision ||
        (token >> 4) != specialFiles.generation || entry >= specialFiles.count) return Stale;
    strcpy(chosen, specialFiles.names[entry]);
    if (chosen[0]) {
      char folder[sizeof(SCRIPTS_FUNCS_PATH) + sizeof(SCRIPTS_RGB_PATH)];
      specialFileFolder(line.func, folder);
      const auto ext = specialScriptFunction(line.func) ? SCRIPTS_EXT : SOUNDS_EXT;
      if (!isFilePatternAvailable(folder, chosen, ext)) return Stale;
    }
  }
  bool reload = false;
  {
    MixerExclusion lock;
    if (modelMayBeLive()) return Live;
    if (revision != specialRevision(line, slot)) return Stale;
    auto updated = line;
    if (field == SpecialValue && specialFileFunction(line.func)) {
      if (!line.swtch || !isAssignableFunctionAvailable(line.func, true)) return Invalid;
      strncpy(updated.play.name, chosen, sizeof(updated.play.name));
    } else {
      if (!specialOptionAvailable(line, field, value)) return Invalid;
      switch (field) {
        case SpecialTrigger:
          if (!line.swtch && value) {
            unsigned action = 0;
            while (action < FUNC_MAX && !isAssignableFunctionAvailable(action, true)) ++action;
            if (action == FUNC_MAX) return Invalid;
            initSpecialAction(updated, action);
          }
          updated.swtch = value;
          if (!value) updated.active = 0;
          break;
        case SpecialAction: if (updated.func != value) initSpecialAction(updated, value); break;
        case SpecialEnabled: updated.active = value; break;
        case SpecialRepeat: updated.repeat = value; break;
        case SpecialMode:
          if (updated.all.mode != value) {
            updated.all.mode = value;
            updated.all.val = 0;
            if (value == FUNC_ADJUST_GVAR_GVAR && updated.all.param == 0) updated.all.val = 1;
          }
          validateSFGV(&updated);
          break;
        case SpecialIndex:
          if (line.func == FUNC_OVERRIDE_CHANNEL) updated.all.param = value - 1;
#if defined(FUNCTION_SWITCHES)
          else if (line.func == FUNC_PUSH_CUST_SWITCH) updated.all.param = switchGetCustomSwitchIdx(value);
#endif
          else updated.all.param = value;
          if (line.func == FUNC_ADJUST_GVAR) {
            if (updated.all.mode == FUNC_ADJUST_GVAR_GVAR && updated.all.param == updated.all.val)
              updated.all.val = updated.all.param == 0 ? 1 : 0;
            validateSFGV(&updated);
          }
          break;
        case SpecialValue:
          if (line.func == FUNC_TRAINER) updated.all.param = value;
          else updated.all.val = value;
          break;
        default: return Invalid;
      }
    }
    if (!memcmp(&updated, &line, sizeof(line))) return Applied;
    reload = specialScriptFunction(line.func) || specialScriptFunction(updated.func);
    line = updated;
    storageDirty(EE_MODEL);
  }
  if (reload) LUA_LOAD_MODEL_SCRIPTS();
  return Applied;
}

bool browseSwitchAvailable(int value)
{
  return value >= SWSRC_FIRST_IN_MIXES && value <= SWSRC_LAST_IN_MIXES &&
         isSwitchAvailableInMixes(value);
}

uint8_t applyFlightEdit(const uint8_t (&request)[7])
{
  const unsigned slot = request[1] & 0xf;
  const int field = request[2] & 0x3f;
  const uint32_t revision = uint32_t(request[4]) | uint32_t(request[5]) << 8 |
                            uint32_t(request[2] >> 6) << 16;
  const int value = int16_t(uint16_t(request[3]) | uint16_t(request[6]) << 8);
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (!modelFMEnabled() || slot >= MAX_FLIGHT_MODES) return Invalid;
  auto& mode = *flightModeAddress(slot);
  if ((rowRevision(mode, slot) & FlightRevisionMask) != revision) return Stale;
  auto updated = mode;
  if (field >= FlightName && field < FlightName + int(FlightNameParts)) {
    const unsigned part = field - FlightName;
    const auto result = applyLineName(updated.name, LEN_FLIGHT_MODE_NAME, slot, 0xc0 | part,
                                      part, uint16_t(value), revision, FlightNameParts);
    if (result != Applied) return result;
  } else if (field == FlightSwitch) {
    if (!slot || !browseSwitchAvailable(value)) return Invalid;
    updated.swtch = value;
  } else if (field == FlightFadeIn || field == FlightFadeOut) {
    if (value < 0 || value > DELAY_MAX) return Invalid;
    if (field == FlightFadeIn) updated.fadeIn = value;
    else updated.fadeOut = value;
  } else if (field >= FlightTrimMode && field < FlightTrimMode + keysGetMaxTrims()) {
    const unsigned trim = field - FlightTrimMode;
    if (!isFlightTrimModeAvailable(slot, trim, value)) return Invalid;
    updated.trim[trim].mode = value;
  } else if (field >= FlightTrimValue && field < FlightTrimValue + keysGetMaxTrims()) {
    auto& trim = updated.trim[field - FlightTrimValue];
    if (!isFlightTrimValueEditable(slot, trim.mode) || abs(value) > flightTrimLimit()) return Invalid;
    trim.value = value;
  } else {
    return Invalid;
  }
  if (memcmp(&mode, &updated, sizeof(mode))) {
    mode = updated;
    storageDirty(EE_MODEL);
  }
  return Applied;
}

#if defined(GVARS)
unsigned gvarModeCount()
{
  return modelFMEnabled() ? MAX_FLIGHT_MODES : 1;
}

uint32_t gvarRevision(unsigned slot)
{
  uint32_t revision = rowRevision(g_model.gvars[slot], slot);
  for (unsigned fm = 0; fm < gvarModeCount(); ++fm)
    revision = (revision ^ uint16_t(GVAR_VALUE(slot, fm))) * 16777619u;
  return revision & FlightRevisionMask;
}

uint8_t applyGVarEdit(const uint8_t (&request)[7])
{
  const unsigned slot = request[1] & 0xf;
  const unsigned field = request[2] & 0x3f;
  const uint32_t revision = uint32_t(request[4]) | uint32_t(request[5]) << 8 |
                            uint32_t(request[2] >> 6) << 16;
  const int16_t value = int16_t(uint16_t(request[3]) | uint16_t(request[6]) << 8);
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (!modelGVEnabled() || slot >= MAX_GVARS) return Invalid;
  if (gvarRevision(slot) != revision) return Stale;
  auto& config = g_model.gvars[slot];
  const auto minimum = gvarMinimum(slot);
  const auto maximum = gvarMaximum(slot);
  if (field >= GVarName && field < GVarName + GVarNameParts) {
    const unsigned part = field - GVarName;
    const auto result = applyLineName(config.name, LEN_GVAR_NAME, slot, 0xc8 | part,
                                      part, uint16_t(value), revision, GVarNameParts);
    if (result != Applied || part + 1 < GVarNameParts) return result;
  } else if (field >= GVarReference && field < GVarReference + gvarModeCount()) {
    const unsigned fm = field - GVarReference;
    if (value >= int(gvarModeCount())) return Invalid;
    return setGVarReference(slot, fm, value) ? Applied : Invalid;
  } else if (field >= GVarLocalValue && field < GVarLocalValue + gvarModeCount()) {
    const unsigned fm = field - GVarLocalValue;
    if (gvarReferenceMode(slot, fm) >= 0 || value < minimum || value > maximum) return Invalid;
    setGVarValue(slot, value, fm);
    return Applied;
  } else if (field == GVarMinimum || field == GVarMaximum) {
    if (field == GVarMinimum) {
      if (value < GVAR_MIN || value > maximum) return Invalid;
      config.min = value - GVAR_MIN;
    } else {
      if (value < minimum || value > GVAR_MAX) return Invalid;
      config.max = GVAR_MAX - value;
    }
    for (unsigned fm = 0; fm < MAX_FLIGHT_MODES; ++fm) {
      if (gvarReferenceMode(slot, fm) < 0) {
        GVAR_VALUE(slot, fm) = limit(gvarMinimum(slot), GVAR_VALUE(slot, fm), gvarMaximum(slot));
      }
    }
  } else {
    if (value != 0 && value != 1) return Invalid;
    switch (field) {
      case GVarUnit: config.unit = value; break;
      case GVarPrecision: config.prec = value; break;
      case GVarPopup: config.popup = value; break;
      default: return Invalid;
    }
  }
  storageDirty(EE_MODEL);
  return Applied;
}
#endif

uint16_t timerRevision(unsigned slot)
{
  auto config = g_model.timers[slot];
  config.value = 0;  // The persisted runtime value is separate from the configuration.
  return rowRevision(config, slot);
}

uint8_t applyTimerEdit(const uint8_t (&request)[7])
{
  const unsigned slot = request[1] & 3;
  const unsigned field = request[2] & 0xf;
  const uint16_t revision = request[4] | uint16_t(request[5]) << 8;
  const uint16_t payload = request[3] | uint16_t(request[6]) << 8;
  const unsigned upper = (request[2] >> 4) | ((request[1] & 12) << 2);
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (slot >= TIMERS || (field != TimerStart && upper)) return Invalid;
  if (timerRevision(slot) != revision) return Stale;
  auto& timer = g_model.timers[slot];
  auto updated = timer;
  if (field >= TimerName && field < TimerName + TimerNameParts) {
    const unsigned part = field - TimerName;
    const auto result = applyLineName(updated.name, LEN_TIMER_NAME, slot, 0xd0 | part,
                                      part, payload, revision, TimerNameParts);
    if (result != Applied || part + 1 < TimerNameParts) return result;
  } else {
    switch (field) {
      case TimerMode:
        if (payload > TMRMODE_MAX) return Invalid;
        updated.mode = payload;
        break;
      case TimerSwitch:
        if (!browseSwitchAvailable(int16_t(payload))) return Invalid;
        updated.swtch = int16_t(payload);
        break;
      case TimerStart:
        updated.start = (upper << 16) | payload;
        break;
      case TimerDirection:
        if (!timer.start || payload > 1) return Invalid;
        updated.showElapsed = payload;
        break;
      case TimerMinuteBeep:
        if (payload > 1) return Invalid;
        updated.minuteBeep = payload;
        break;
      case TimerCountdown:
        if (payload >= COUNTDOWN_COUNT) return Invalid;
        updated.extraHaptic = payload > COUNTDOWN_NON_HAPTIC_LAST + 1;
        updated.countdownBeep = updated.extraHaptic ? payload - COUNTDOWN_NON_HAPTIC_LAST - 1 : payload;
        break;
      case TimerCountdownStart:
        if (payload > 3) return Invalid;
        updated.countdownStart = int(payload) - 2;
        break;
      case TimerPersistence:
        if (payload > 2) return Invalid;
        updated.persistent = payload;
        break;
      default:
        return Invalid;
    }
  }
  if (!memcmp(&timer, &updated, sizeof(timer))) return Applied;
  const bool presetChanged = updated.start != timer.start;
  timer = updated;
  if (presetChanged) timerSet(slot, timer.start);
  storageDirty(EE_MODEL);
  return Applied;
}

struct SetupSetting {
  const char* label;
  int value;
  int min;
  int max;
  SetupKind kind = SetupChoice;
  const char* const* labels = nullptr;
  unsigned mask = 0xff;
  int inherited = -1;
};

constexpr const char* offOn[] = {"Off", "On"};
constexpr const char* warningPositions[] = {"Off", "Up", "Middle", "Down"};
constexpr const char* potModes[] = {"Off", "Manual", "Auto"};

#if defined(GUI) && defined(COLORLCD)
bool setupFeature(unsigned field, SetupSetting& spec, int value = -1)
{
  // Read and write the same overrides as the radio's Enabled Features page.
#define RIO_SETUP_FEATURE(which, title, setting)                            \
  case which:                                                              \
    spec = {title, g_model.setting, OVERRIDE_GLOBAL, OVERRIDE_ON,            \
            SetupChoice, STR_ADCFILTERVALUES, 7u,                           \
            g_eeGeneral.setting ? OVERRIDE_OFF : OVERRIDE_ON};              \
    if (value >= OVERRIDE_GLOBAL) g_model.setting = value;                 \
    return true
  switch (field) {
    RIO_SETUP_FEATURE(FeatureThemes, STR_MAIN_MENU_THEMES, radioThemesDisabled);
    RIO_SETUP_FEATURE(FeatureGlobalFunctions, STR_MENUSPECIALFUNCS, radioGFDisabled);
    RIO_SETUP_FEATURE(FeatureTrainer, STR_MENUTRAINER, radioTrainerDisabled);
#if defined(HELI)
    RIO_SETUP_FEATURE(FeatureHeli, STR_MENUHELISETUP, modelHeliDisabled);
#endif
#if defined(FLIGHT_MODES)
    RIO_SETUP_FEATURE(FeatureFlightModes, STR_MENUFLIGHTMODES, modelFMDisabled);
#endif
#if defined(GVARS)
    RIO_SETUP_FEATURE(FeatureGlobalVariables, STR_MENU_GLOBAL_VARS, modelGVDisabled);
#endif
    RIO_SETUP_FEATURE(FeatureCurves, STR_MENUCURVES, modelCurvesDisabled);
    RIO_SETUP_FEATURE(FeatureLogicalSwitches, STR_MENULOGICALSWITCHES, modelLSDisabled);
    RIO_SETUP_FEATURE(FeatureSpecialFunctions, STR_MENUCUSTOMFUNC, modelSFDisabled);
#if defined(LUA_MODEL_SCRIPTS)
    RIO_SETUP_FEATURE(FeatureLuaScripts, STR_MENUCUSTOMSCRIPTS, modelCustomScriptsDisabled);
#endif
    RIO_SETUP_FEATURE(FeatureTelemetry, STR_MENUTELEMETRY, modelTelemetryDisabled);
    default: return false;
  }
#undef RIO_SETUP_FEATURE
}
#endif

bool setupSourceAvailable(unsigned field, int source)
{
  if (field == ThrottleTrace)
    return source >= MIXSRC_FIRST_STICK && source <= MIXSRC_LAST_CH &&
           isThrottleSourceAvailable(source) && source2ThrottleSource(source) >= 0;
  return source >= MIXSRC_FIRST_TRIM && source <= MIXSRC_LAST_TRIM &&
         isSourceAvailable(source);
}

bool setupSetting(unsigned field, unsigned index, SetupSetting& spec)
{
  if (index && field != SwitchWarning && field != PotWarning && field != CenterBeep) return false;
  switch (field) {
    case ResetTrims:
      spec = {"Reset trims", 0, 1, 1, SetupAction};
      break;
    case JitterFilter:
      spec = {STR_JITTER_FILTER, g_model.jitterFilter, 0, 2, SetupChoice, STR_ADCFILTERVALUES};
      break;
    case CenterBeep: {
      const unsigned sticks = adcGetMaxInputs(ADC_INPUT_MAIN);
      const unsigned pot = index >= sticks ? index - sticks : 0;
      if (index >= sticks &&
          (pot >= adcGetMaxInputs(ADC_INPUT_FLEX) ||
           !IS_POT_SLIDER_AVAILABLE(pot) || IS_POT_MULTIPOS(pot))) return false;
      const char* label = index < sticks ? getAnalogShortLabel(index) : getAnalogLabel(ADC_INPUT_FLEX, pot);
      spec = {label, int(bfSingleBitGet<BeepANACenter>(g_model.beepANACenter, index)),
              0, 1, SetupChoice, offOn};
      break;
    }
    case ThrottleReverse:
      spec = {"Throttle reversed", g_model.throttleReversed, 0, 1, SetupChoice, offOn};
      break;
    case ThrottleTrace:
      spec = {"Throttle source", throttleSource2Source(g_model.thrTraceSrc),
              MIXSRC_FIRST_STICK, MIXSRC_LAST_CH, SetupSource};
      break;
    case ThrottleTrim:
      spec = {"Throttle trim", g_model.thrTrim, 0, 1, SetupChoice, offOn};
      break;
    case ThrottleTrimSource:
      spec = {"Throttle trim source", g_model.getThrottleStickTrimSource(),
              MIXSRC_FIRST_TRIM, MIXSRC_LAST_TRIM, SetupSource};
      break;
    case TrimIncrement:
      spec = {"Trim step", g_model.trimInc, -2, 2, SetupChoice, STR_VTRIMINC};
      break;
    case ExtendedTrims:
      spec = {"Extended trims", g_model.extendedTrims, 0, 1, SetupChoice, offOn};
      break;
    case TrimDisplay:
      spec = {"Display trims", g_model.displayTrims, 0, 2, SetupChoice, STR_VDISPLAYTRIMS};
      break;
#if defined(USE_HATS_AS_KEYS)
    case HatsSetting:
      spec = {"Hats mode", g_model.hatsMode, HATSMODE_TRIMS_ONLY, HATSMODE_GLOBAL, SetupChoice, STR_HATSOPT};
      break;
#endif
    case DisplayChecklist:
      spec = {"Display checklist", g_model.displayChecklist, 0, 1, SetupChoice, offOn};
      break;
    case InteractiveChecklist:
      if (!g_model.displayChecklist) return false;
      spec = {"Interactive checklist", g_model.checklistInteractive, 0, 1, SetupChoice, offOn};
      break;
    case ThrottleWarning:
      spec = {"Throttle warning", !g_model.disableThrottleWarning, 0, 1, SetupChoice, offOn};
      break;
    case CustomThrottleWarning:
      if (g_model.disableThrottleWarning) return false;
      spec = {"Custom throttle warning", g_model.enableCustomThrottleWarning, 0, 1, SetupChoice, offOn};
      break;
    case ThrottleWarningPosition:
      if (g_model.disableThrottleWarning || !g_model.enableCustomThrottleWarning) return false;
      spec = {"Throttle idle position", g_model.customThrottleWarningPosition, -100, 100, SetupNumber};
      break;
    case SwitchWarning:
      if (index >= switchGetMaxAllSwitches() || !SWITCH_WARNING_ALLOWED(index)) return false;
      spec = {switchGetDefaultName(index), g_model.getSwitchWarning(index), 0, 3, SetupChoice,
              warningPositions, g_model.getSwitchType(index) == SWITCH_3POS ? 0xfu : 0xbu};
      break;
    case PotWarningMode:
      for (unsigned i = 0; i < MAX_POTS; ++i) {
        if (IS_POT_AVAILABLE(i)) {
          spec = {"Pot and slider warnings", g_model.potsWarnMode, POTS_WARN_OFF, POTS_WARN_AUTO, SetupChoice, potModes};
          return true;
        }
      }
      return false;
    case PotWarning:
      if (!g_model.potsWarnMode || index >= MAX_POTS || !IS_POT_AVAILABLE(index)) return false;
      spec = {getPotLabel(index), !!(g_model.potsWarnEnabled & (1u << index)), 0, 1, SetupChoice, offOn};
      break;
    default:
#if defined(GUI) && defined(COLORLCD)
      return setupFeature(field, spec);
#else
      return false;
#endif
  }
  return true;
}

uint16_t setupRevision()
{
  const int16_t settings[] = {
    g_model.throttleReversed, throttleSource2Source(g_model.thrTraceSrc), g_model.thrTrim,
    g_model.getThrottleStickTrimSource(), g_model.trimInc, g_model.extendedTrims,
    g_model.displayTrims,
#if defined(USE_HATS_AS_KEYS)
    g_model.hatsMode,
#endif
    g_model.displayChecklist, g_model.checklistInteractive, g_model.disableThrottleWarning,
    g_model.enableCustomThrottleWarning, g_model.customThrottleWarningPosition, g_model.potsWarnMode
  };
  const auto model = activeModelId();
  uint16_t revision = model ^ (model >> 16);
  revision ^= rowRevision(settings, SetupEditMarker) ^ rowRevision(g_model.switchWarning, SwitchWarning) ^
              rowRevision(g_model.potsWarnEnabled, PotWarning) ^
              rowRevision(g_model.beepANACenter, CenterBeep) ^ g_model.jitterFilter;
#if defined(GUI) && defined(COLORLCD)
  uint8_t features[FeatureTelemetry - FeatureThemes + 1] = {};
  for (unsigned field = FeatureThemes; field <= FeatureTelemetry; ++field) {
    SetupSetting spec{};
    if (setupFeature(field, spec))
      features[field - FeatureThemes] = spec.value | (spec.inherited << 2);
  }
  revision ^= rowRevision(features, FeatureThemes);
#endif
  return revision;
}

uint8_t applySetupEdit(const uint8_t (&request)[7])
{
  const unsigned field = request[2] & 0x1f;
  const unsigned index = request[6];
  const uint16_t revision = request[4] | uint16_t(request[5]) << 8;
  // The field uses five bits. The remaining three carry the signed value's high bits.
  const unsigned packed = request[3] | (unsigned(request[2] >> 5) << 8);
  const int value = (packed & 0x400) ? int(packed) - 0x800 : int(packed);
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (revision != setupRevision()) return Stale;
  SetupSetting spec{};
  if (!setupSetting(field, index, spec) || value < spec.min || value > spec.max) return Invalid;
  if (spec.kind == SetupChoice && !(spec.mask & (1u << (value - spec.min)))) return Invalid;
  if (spec.kind == SetupSource && !setupSourceAvailable(field, value)) return Invalid;
  if (spec.value == value) return Applied;
  switch (field) {
    case ThrottleReverse: g_model.throttleReversed = value; break;
    case ThrottleTrace: g_model.thrTraceSrc = source2ThrottleSource(value); break;
    case ThrottleTrim: g_model.thrTrim = value; break;
    case ThrottleTrimSource: g_model.setThrottleStickTrimSource(value); break;
    case TrimIncrement: g_model.trimInc = value; break;
    case ExtendedTrims: g_model.extendedTrims = value; break;
    case TrimDisplay: g_model.displayTrims = value; break;
    case ResetTrims:
      for (auto& mode : g_model.flightModeData) memclear(&mode.trim, sizeof(mode.trim));
      AUDIO_WARNING1();
      break;
    case JitterFilter: g_model.jitterFilter = value; break;
    case CenterBeep:
      BFBIT_FLIP(g_model.beepANACenter, bfBit<BeepANACenter>(index));
      break;
#if defined(USE_HATS_AS_KEYS)
    case HatsSetting: g_model.hatsMode = value; break;
#endif
    case DisplayChecklist: g_model.displayChecklist = value; break;
    case InteractiveChecklist: g_model.checklistInteractive = value; break;
    case ThrottleWarning: g_model.disableThrottleWarning = !value; break;
    case CustomThrottleWarning: g_model.enableCustomThrottleWarning = value; break;
    case ThrottleWarningPosition: g_model.customThrottleWarningPosition = value; break;
    case SwitchWarning: g_model.setSwitchWarning(index, value); break;
    case PotWarningMode: g_model.potsWarnMode = value; break;
    case PotWarning:
      if (value) {
        g_model.potsWarnEnabled |= 1u << index;
        if (g_model.potsWarnMode == POTS_WARN_MANUAL) SAVE_POT_POSITION(index);
      } else {
        g_model.potsWarnEnabled &= ~(1u << index);
      }
      break;
    default:
#if defined(GUI) && defined(COLORLCD)
      if (setupFeature(field, spec, value)) break;
#endif
      return Invalid;
  }
  storageDirty(EE_MODEL);
  return Applied;
}

unsigned setupPageEnd(unsigned first)
{
  if (first >= SetupFeatures) return SetupFeatures + FeatureTelemetry - FeatureThemes + 1;
  if (first >= SetupOther) return SetupOther + 1 + MAX_ANALOG_INPUTS;
  if (first < SetupThrottle) return 3;
  if (first < SetupTrims) return SetupThrottle + 4;
  if (first < SetupWarnings) return SetupTrims + 5;
  if (first < SetupTraceChoices) return SetupPots + MAX_POTS;
  if (first < SetupTrimChoices) return SetupTraceChoices + MIXSRC_LAST_CH + 1;
  return SetupTrimChoices + MIXSRC_LAST_TRIM + 1;
}

unsigned setupFieldAt(unsigned row, unsigned& index)
{
  index = 0;
  if (row >= SetupFeatures) return FeatureThemes + row - SetupFeatures;
  if (row == SetupOther) return JitterFilter;
  if (row > SetupOther) {
    index = row - SetupOther - 1;
    return CenterBeep;
  }
  if (row < SetupTrims) return ThrottleReverse + row - SetupThrottle;
  if (row == SetupTrims + 4) return ResetTrims;
  if (row < SetupWarnings) return TrimIncrement + row - SetupTrims;
  if (row < SetupSwitches) return DisplayChecklist + row - SetupWarnings;
  if (row < SetupPots - 1) {
    index = row - SetupSwitches;
    return SwitchWarning;
  }
  if (row == SetupPots - 1) return PotWarningMode;
  index = row - SetupPots;
  return PotWarning;
}

bool setupRowAvailable(unsigned row)
{
  if (row < SetupThrottle) return row < 3;
  if (row >= SetupFeatures) {
    SetupSetting spec{};
    return setupSetting(FeatureThemes + row - SetupFeatures, 0, spec);
  }
  if (row >= SetupOther) {
    unsigned index;
    const unsigned field = setupFieldAt(row, index);
    SetupSetting spec{};
    return setupSetting(field, index, spec);
  }
  if (row >= SetupTrimChoices) return setupSourceAvailable(ThrottleTrimSource, row - SetupTrimChoices);
  if (row >= SetupTraceChoices) return setupSourceAvailable(ThrottleTrace, row - SetupTraceChoices);
  unsigned index;
  const auto field = setupFieldAt(row, index);
  if (row >= SetupWarnings + 5 && row < SetupSwitches) return false;
  SetupSetting spec{};
  return setupSetting(field, index, spec);
}

void fillSetupRow(Row& row, unsigned cursor)
{
  if (cursor < SetupThrottle) {
    row.number(cursor);
    return;
  }
  if (cursor >= SetupTraceChoices && cursor < SetupOther) {
    const unsigned source = cursor - (cursor < SetupTrimChoices ? SetupTraceChoices : SetupTrimChoices);
    row.number(source);
    row.add(getSourceString(source));
    return;
  }
  unsigned index;
  const auto field = setupFieldAt(cursor, index);
  SetupSetting spec{};
  if (!setupSetting(field, index, spec)) return;
  row.number(field);
  row.number(index);
  row.number(setupRevision());
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.signedNumber(spec.value);
  row.add(spec.label, 40);
  row.number(spec.kind);
  row.signedNumber(spec.min);
  row.signedNumber(spec.max);
  row.number(spec.mask);
  if (spec.kind == SetupChoice) {
    for (int i = spec.min; i <= spec.max; ++i) row.add(spec.labels[i - spec.min]);
    if (spec.inherited >= 0) row.add(spec.labels[spec.inherited]);
  } else if (spec.kind == SetupSource) {
    row.add(setupSourceAvailable(field, spec.value) ? getSourceString(spec.value) : "");
  }
}

#if defined(HELI)
constexpr uint16_t HeliRoute = 0x8200;
constexpr uint16_t HeliRouteMask = 0xfe00;
constexpr unsigned HeliSourceStart = 0x10;
constexpr uint8_t HeliEditMarker = 0x35;
enum HeliField : unsigned {
  HeliType, HeliRing, HeliElevator, HeliElevatorWeight, HeliAileron,
  HeliAileronWeight, HeliCollective, HeliCollectiveWeight, HeliCount
};
static_assert(HeliSourceStart + MIXSRC_LAST_CH < 0x200);

bool heliSourceAvailable(int source)
{
  return source >= 0 && source <= MIXSRC_LAST_CH && source <= UINT8_MAX && isSourceAvailable(source);
}

SetupSetting heliSetting(unsigned field)
{
  const auto& swash = g_model.swashR;
  switch (field) {
    case HeliType: return {STR_SWASHTYPE, swash.type, 0, SWASH_TYPE_MAX, SetupChoice, STR_VSWASHTYPE};
    case HeliRing: return {STR_SWASHRING, swash.value, 0, 100, SetupNumber};
    case HeliElevator: return {STR_ELEVATOR, swash.elevatorSource, 0, MIXSRC_LAST_CH, SetupSource};
    case HeliElevatorWeight: return {"Elevator weight", swash.elevatorWeight, -100, 100, SetupNumber};
    case HeliAileron: return {STR_AILERON, swash.aileronSource, 0, MIXSRC_LAST_CH, SetupSource};
    case HeliAileronWeight: return {"Aileron weight", swash.aileronWeight, -100, 100, SetupNumber};
    case HeliCollective: return {STR_COLLECTIVE, swash.collectiveSource, 0, MIXSRC_LAST_CH, SetupSource};
    default: return {"Collective weight", swash.collectiveWeight, -100, 100, SetupNumber};
  }
}

uint16_t heliRevision()
{
  const auto model = activeModelId();
  int16_t values[HeliCount];
  for (unsigned field = 0; field < HeliCount; ++field) values[field] = heliSetting(field).value;
  return model ^ (model >> 16) ^ rowRevision(values, HeliEditMarker);
}

unsigned heliPageEnd(unsigned first)
{
  return first < HeliSourceStart ? HeliCount : HeliSourceStart + MIXSRC_LAST_CH + 1;
}

void fillHeliRow(Row& row, unsigned cursor)
{
  if (cursor >= HeliSourceStart) {
    const unsigned source = cursor - HeliSourceStart;
    row.number(source);
    row.add(getSourceString(source));
    return;
  }
  const auto spec = heliSetting(cursor);
  row.number(cursor);
  row.number(0);
  row.number(heliRevision());
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.signedNumber(spec.value);
  row.add(spec.label);
  row.number(spec.kind);
  row.signedNumber(spec.min);
  row.signedNumber(spec.max);
  row.number(spec.mask);
  if (spec.kind == SetupChoice) {
    for (int i = spec.min; i <= spec.max; ++i) row.add(spec.labels[i - spec.min]);
  } else if (spec.kind == SetupSource) {
    row.add(heliSourceAvailable(spec.value) ? getSourceString(spec.value) : "");
  }
}

uint8_t applyHeliEdit(const uint8_t (&request)[7])
{
  const unsigned field = request[2];
  const int value = int16_t(request[3] | uint16_t(request[4]) << 8);
  const uint16_t revision = request[5] | uint16_t(request[6]) << 8;
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (!modelHeliEnabled() || field >= HeliCount) return Invalid;
  if (revision != heliRevision()) return Stale;
  const auto spec = heliSetting(field);
  if (value < spec.min || value > spec.max ||
      (spec.kind == SetupSource && !heliSourceAvailable(value))) return Invalid;
  if (spec.value == value) return Applied;
  auto& swash = g_model.swashR;
  switch (field) {
    case HeliType: swash.type = value; break;
    case HeliRing: swash.value = value; break;
    case HeliElevator: swash.elevatorSource = value; break;
    case HeliElevatorWeight: swash.elevatorWeight = value; break;
    case HeliAileron: swash.aileronSource = value; break;
    case HeliAileronWeight: swash.aileronWeight = value; break;
    case HeliCollective: swash.collectiveSource = value; break;
    case HeliCollectiveWeight: swash.collectiveWeight = value; break;
    default: return Invalid;
  }
  storageDirty(EE_MODEL);
  return Applied;
}
#endif

#if defined(FUNCTION_SWITCHES)
constexpr uint16_t FunctionSwitchRoute = 0x8400, FunctionSwitchRouteMask = 0xfe00;
constexpr uint8_t FunctionSwitchEditMarker = 0x36, FunctionSwitchNameMarker = 0x37;
constexpr unsigned FsDetailsStart = 0x20, FsDetailsStride = 16, FsGroupCount = 3;
constexpr unsigned FsGroupStart = 0x120;
static_assert(NUM_FUNCTIONS_SWITCHES <= 16 && LEN_SWITCH_NAME == 3);
enum FunctionSwitchField : unsigned {
  FsSelect, FsName, FsType, FsGroup, FsStartup,
  FsOffR, FsOffG, FsOffB, FsOnR, FsOnG, FsOnB, FsOffLua, FsOnLua,
  FsGroupAlways, FsGroupStartup, FsSelectGroup
};

constexpr const char* fsGroups[] = {"None", "Group 1", "Group 2", "Group 3"};
constexpr const char* fsStartup[] = {"Off", "On", "Last"};

int fsPhysicalIndex(unsigned ordinal)
{
  for (unsigned i = 0; i < switchGetMaxSwitches(); ++i)
    if (switchIsCustomSwitch(i) && ordinal-- == 0) return i;
  return -1;
}

uint16_t functionSwitchRevision()
{
  const auto model = activeModelId();
  uint16_t revision = model ^ (model >> 16) ^ FunctionSwitchEditMarker;
  for (unsigned ordinal = 0; ordinal < NUM_FUNCTIONS_SWITCHES; ++ordinal) {
    const int sw = fsPhysicalIndex(ordinal);
    if (sw < 0) break;
    const uint8_t settings[] = {
      uint8_t(g_model.cfsType(sw)), g_model.cfsGroup(sw), uint8_t(g_model.cfsStart(sw)),
#if defined(FUNCTION_SWITCHES_RGB_LEDS)
      g_model.cfsOffColor(sw).r, g_model.cfsOffColor(sw).g, g_model.cfsOffColor(sw).b,
      g_model.cfsOnColor(sw).r, g_model.cfsOnColor(sw).g, g_model.cfsOnColor(sw).b,
      g_model.cfsOffColorLuaOverride(sw), g_model.cfsOnColorLuaOverride(sw),
#endif
    };
    revision = rowRevision(settings, revision ^ ordinal);
    const auto* name = g_model.cfsName(sw);
    for (unsigned i = 0; i < LEN_SWITCH_NAME; ++i) revision = revision * 31u + uint8_t(name[i]);
  }
  for (unsigned group = 1; group <= FsGroupCount; ++group)
    revision = revision * 31u + g_model.cfsGroupAlwaysOn(group);
  return revision;
}

int fsGroupStartValue(unsigned group)
{
  const int sw = groupDefaultSwitch(group);
  if (sw < 0) return 0;
  for (unsigned ordinal = 0; ordinal < NUM_FUNCTIONS_SWITCHES; ++ordinal)
    if (fsPhysicalIndex(ordinal) == sw) return ordinal + 1;
  return NUM_FUNCTIONS_SWITCHES + 1;
}

bool fsSetting(unsigned field, unsigned index, SetupSetting& spec)
{
  if (field == FsSelectGroup || field == FsGroupAlways || field == FsGroupStartup) {
    if (index == 0 || index > FsGroupCount || firstSwitchInGroup(index) < 0) return false;
    if (field == FsSelectGroup) spec = {fsGroups[index], 0, 0, 0, SetupAction};
    if (field == FsGroupAlways) spec = {"Always on", g_model.cfsGroupAlwaysOn(index), 0, 1, SetupChoice, offOn};
    if (field == FsGroupStartup) {
      unsigned mask = 1;
      for (unsigned ordinal = 0; ordinal < NUM_FUNCTIONS_SWITCHES; ++ordinal) {
        const int sw = fsPhysicalIndex(ordinal);
        if (sw >= 0 && g_model.cfsGroup(sw) == index) mask |= 1u << (ordinal + 1);
      }
      if (!g_model.cfsGroupAlwaysOn(index)) mask |= 1u << (NUM_FUNCTIONS_SWITCHES + 1);
      spec = {"Startup switch", fsGroupStartValue(index), 0, NUM_FUNCTIONS_SWITCHES + 1, SetupChoice, nullptr, mask};
    }
    return true;
  }
  const int sw = fsPhysicalIndex(index);
  if (sw < 0) return false;
  const int type = g_model.cfsType(sw);
  const unsigned group = g_model.cfsGroup(sw);
  switch (field) {
    case FsSelect: spec = {switchGetDefaultName(sw), 0, 0, 0, SetupAction}; return true;
    case FsName: spec = {"Name", 0, 0, LEN_SWITCH_NAME, SetupAction}; return true;
    case FsType: {
      unsigned mask = ((1u << (SWITCH_GLOBAL + 1)) - 1) & ~(1u << SWITCH_3POS);
      if (group && g_model.cfsGroupAlwaysOn(group)) mask &= ~(1u << SWITCH_TOGGLE);
      spec = {"Type", type, SWITCH_NONE, SWITCH_GLOBAL, SetupChoice, STR_SWTYPES, mask};
      return true;
    }
    case FsGroup: {
      if (type == SWITCH_NONE || type == SWITCH_GLOBAL) return false;
      unsigned mask = 15;
      if (type == SWITCH_TOGGLE)
        for (unsigned g = 1; g <= FsGroupCount; ++g)
          if (g_model.cfsGroupAlwaysOn(g)) mask &= ~(1u << g);
      spec = {"Group", int(group), 0, FsGroupCount, SetupChoice, fsGroups, mask};
      return true;
    }
    case FsStartup:
      if (type != SWITCH_2POS || group != 0) return false;
      spec = {"Startup position", g_model.cfsStart(sw), FS_START_OFF, FS_START_PREVIOUS, SetupChoice, fsStartup};
      return true;
#if defined(FUNCTION_SWITCHES_RGB_LEDS)
    case FsOffR: case FsOffG: case FsOffB:
    case FsOnR: case FsOnG: case FsOnB: {
      static constexpr const char* labels[] = {"Off red", "Off green", "Off blue", "On red", "On green", "On blue"};
      auto& color = field < FsOnR ? g_model.cfsOffColor(sw) : g_model.cfsOnColor(sw);
      const unsigned shift = (2 - (field - FsOffR) % 3) * 8;
      spec = {labels[field - FsOffR], int(color.getColor() >> shift & 0xff), 0, 255, SetupNumber};
      return true;
    }
    case FsOffLua:
      spec = {"Off color Lua override", g_model.cfsOffColorLuaOverride(sw), 0, 1, SetupChoice, offOn};
      return true;
    case FsOnLua:
      spec = {"On color Lua override", g_model.cfsOnColorLuaOverride(sw), 0, 1, SetupChoice, offOn};
      return true;
#endif
    default: return false;
  }
}

unsigned fsFieldAt(unsigned cursor, unsigned& index)
{
  if (cursor < NUM_FUNCTIONS_SWITCHES) {
    index = cursor;
    return FsSelect;
  }
  if (cursor < FsDetailsStart) {
    index = cursor - NUM_FUNCTIONS_SWITCHES + 1;
    return FsSelectGroup;
  }
  if (cursor < FsGroupStart) {
    index = (cursor - FsDetailsStart) / FsDetailsStride;
    return FsName + (cursor - FsDetailsStart) % FsDetailsStride;
  }
  index = (cursor - FsGroupStart) / 2 + 1;
  return FsGroupAlways + (cursor - FsGroupStart) % 2;
}

unsigned fsPageEnd(unsigned first)
{
  if (first < FsDetailsStart) return NUM_FUNCTIONS_SWITCHES + FsGroupCount;
  if (first < FsGroupStart) return FsDetailsStart +
      ((first - FsDetailsStart) / FsDetailsStride) * FsDetailsStride + FsOnLua - FsName + 1;
  return FsGroupStart + ((first - FsGroupStart) / 2 + 1) * 2;
}

void fillFunctionSwitchRow(Row& row, unsigned cursor)
{
  unsigned index;
  const unsigned field = fsFieldAt(cursor, index);
  SetupSetting spec{};
  if (!fsSetting(field, index, spec)) return;
  row.number(field);
  row.number(index);
  row.number(functionSwitchRevision());
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.signedNumber(spec.value);
  row.add(spec.label);
  row.number(spec.kind);
  row.signedNumber(spec.min);
  row.signedNumber(spec.max);
  row.number(spec.mask);
  if (field == FsName || field == FsSelect) {
    row.add(g_model.cfsName(fsPhysicalIndex(index)), LEN_SWITCH_NAME);
  } else if (field == FsGroupStartup) {
    row.add("Last");
    for (unsigned ordinal = 0; ordinal < NUM_FUNCTIONS_SWITCHES; ++ordinal) {
      const int sw = fsPhysicalIndex(ordinal);
      row.add(sw < 0 ? "" : switchGetDefaultName(sw));
    }
    row.add("Off");
  } else if (spec.kind == SetupChoice) {
    for (int i = spec.min; i <= spec.max; ++i) row.add(spec.labels[i - spec.min]);
  }
}

uint8_t applyFunctionSwitchEdit(const uint8_t (&request)[7])
{
  const bool name = request[1] == FunctionSwitchNameMarker;
  const unsigned field = name ? FsName : request[2];
  const unsigned index = name ? request[3] & 0x0f : request[3];
  const int value = request[4];
  const uint16_t revision = request[5] | uint16_t(request[6]) << 8;
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (revision != functionSwitchRevision()) return Stale;
  SetupSetting spec{};
  if (!fsSetting(field, index, spec)) return Invalid;
  if (!name && (spec.kind == SetupAction || value < spec.min || value > spec.max ||
                (spec.kind == SetupChoice && !(spec.mask & (1u << (value - spec.min)))))) return Invalid;
  if (!name && value == spec.value) return Applied;
  const int sw = fsPhysicalIndex(index);
  switch (field) {
    case FsName: {
      // Three printable ASCII characters or terminators fit in 20 bits in base 96.
      unsigned packed = request[2] | (unsigned(request[4]) << 8) | (unsigned(request[3] >> 4) << 16);
      char decoded[LEN_SWITCH_NAME] = {};
      bool ended = false;
      for (auto& c : decoded) {
        const auto digit = packed % 96;
        packed /= 96;
        if (!digit) ended = true;
        else if (ended) return Invalid;
        else c = digit + 31;
      }
      if (packed) return Invalid;
      memcpy(g_model.cfsName(sw), decoded, sizeof(decoded));
      break;
    }
    case FsType:
      g_model.cfsSetType(sw, SwitchConfig(value));
      if (value == SWITCH_TOGGLE) {
        g_model.cfsSetStart(sw, FS_START_PREVIOUS);
        setFSLogicalState(sw, 0);
      }
#if defined(FUNCTION_SWITCHES_RGB_LEDS)
      if (value == SWITCH_NONE) fsLedRGB(switchGetCustomSwitchIdx(sw), 0);
#endif
      break;
    case FsGroup: {
      const unsigned old = g_model.cfsGroup(sw);
      if (groupHasSwitchOn(value)) setFSLogicalState(sw, 0);
      g_model.cfsSetGroup(sw, value);
      g_model.cfsSetStart(sw, value > 0 && groupDefaultSwitch(value) != -1 ? FS_START_OFF : FS_START_PREVIOUS);
      if (value > 0) setGroupSwitchState(value);
      setGroupSwitchState(old);
      break;
    }
    case FsStartup: g_model.cfsSetStart(sw, fsStartPositionType(value)); break;
    case FsGroupAlways:
      g_model.cfsSetGroupAlwaysOn(index, value);
      setGroupSwitchState(index);
      break;
    case FsGroupStartup: {
      const int selected = value > 0 ? fsPhysicalIndex(value - 1) : -1;
      for (unsigned i = 0; i < switchGetMaxSwitches(); ++i)
        if (switchIsCustomSwitch(i) && g_model.cfsGroup(i) == index)
          g_model.cfsSetStart(i, int(i) == selected ? FS_START_ON : value > 0 ? FS_START_OFF : FS_START_PREVIOUS);
      break;
    }
#if defined(FUNCTION_SWITCHES_RGB_LEDS)
    case FsOffR: case FsOffG: case FsOffB:
    case FsOnR: case FsOnG: case FsOnB: {
      auto& color = field < FsOnR ? g_model.cfsOffColor(sw) : g_model.cfsOnColor(sw);
      const unsigned shift = (2 - (field - FsOffR) % 3) * 8;
      color.setColor((color.getColor() & ~(0xffu << shift)) | (unsigned(value) << shift));
      break;
    }
    case FsOffLua: g_model.cfsSetOffColorLuaOverride(sw, value); break;
    case FsOnLua: g_model.cfsSetOnColorLuaOverride(sw, value); break;
#endif
    default: return Invalid;
  }
  storageDirty(EE_MODEL);
  return Applied;
}
#endif

#if defined(GUI) && defined(COLORLCD)
constexpr uint16_t ModelNotesRoute = 0x8800, ModelNotesMask = 0xf800;
constexpr unsigned NotesChunk = 88;
struct ModelNotesBatch {
  char filename[LEN_MODEL_NAME + sizeof(TEXT_EXT) + LEN_MODEL_FILENAME] = {};
  uint8_t data[NotesChunk * RowsPerRead];
  unsigned length = 0;
  unsigned first = 0;
  unsigned end = 0;
  bool more = false;
};
ModelNotesBatch notesBatch;

bool loadModelNotes(unsigned first)
{
  auto& batch = notesBatch;
  batch = {};
  batch.first = batch.end = first;
  if (!sdMounted() || usbPluggedInStorageMode()) return false;
  const auto name = getModelNotesFile();
  if (name.empty()) return true;
  if (name.size() >= sizeof(batch.filename) || name.find('/') != std::string::npos ||
      name.find('\\') != std::string::npos) return false;
  memcpy(batch.filename, name.data(), name.size());
  const auto path = std::string(MODELS_PATH) + PATH_SEPARATOR + name;
  FIL file;
  auto result = f_open(&file, path.c_str(), FA_READ);
  if (result != FR_OK) return false;
  result = f_lseek(&file, first * NotesChunk);
  UINT count = 0;
  if (result == FR_OK) result = f_read(&file, batch.data, sizeof(batch.data), &count);
  batch.more = f_tell(&file) < f_size(&file);
  const auto closed = f_close(&file);
  if (result != FR_OK || closed != FR_OK) return false;
  batch.length = count;
  batch.end = first + (count + NotesChunk - 1) / NotesChunk;
  return batch.end <= 0x800;
}

void fillModelNotesRow(Row& row, unsigned cursor)
{
  const unsigned start = (cursor - notesBatch.first) * NotesChunk;
  const unsigned length = std::min(NotesChunk, notesBatch.length - start);
  constexpr char digits[] = "0123456789abcdef";
  char encoded[NotesChunk * 2 + 1];
  for (unsigned i = 0; i < length; ++i) {
    const auto byte = notesBatch.data[start + i];
    encoded[2 * i] = digits[byte >> 4];
    encoded[2 * i + 1] = digits[byte & 15];
  }
  encoded[length * 2] = 0;
  row.add(notesBatch.filename, sizeof(notesBatch.filename));
  row.add(encoded, length * 2);
}
#endif

#if defined(LUA_MODEL_SCRIPTS)
constexpr uint16_t ScriptRoute = 0x0100, ScriptSourceRoute = 0x9000;
constexpr uint16_t ScriptSourceCursor = 0x400;
constexpr unsigned ScriptDetails = 0x10, ScriptStride = 16, ScriptFiles = 0x100;
constexpr uint8_t ScriptEditMarker = 0x38, ScriptNameMarker = 0x39;
enum ScriptField : unsigned {
  ScriptSelect, ScriptFile, ScriptName, ScriptDelete,
  ScriptFirstInput, ScriptFirstOutput = ScriptFirstInput + MAX_SCRIPT_INPUTS
};
static_assert(MAX_SCRIPTS <= 16 && LEN_SCRIPT_NAME % 2 == 0 &&
              ScriptFirstOutput + MAX_SCRIPT_OUTPUTS <= ScriptStride + 1);
SpecialFilePage scriptFiles;
int scriptFocus = -1;

uint16_t scriptRevision(unsigned slot)
{
  return rowRevision(g_model.scriptsData[slot], slot ^ ScriptEditMarker);
}

void loadScriptFiles(unsigned start)
{
  auto& files = scriptFiles;
  files.count = 0;
  files.more = false;
  files.next = start;
  files.generation = (files.generation + 1) & 0x7ff;
  if (!sdMounted() || usbPluggedInStorageMode()) return;
  if (start == 0) {
    files.names[files.count++][0] = 0;
    files.next = 1;
  }
  DIR dir;
  if (f_opendir(&dir, SCRIPTS_MIXES_PATH) != FR_OK) return;
  FILINFO info;
  unsigned index = 1;
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
    char name[LEN_FUNCTION_NAME + 1];
    if (!specialFileName(info, SCRIPTS_EXT, name) || strlen(name) > LEN_SCRIPT_FILENAME) continue;
    if (index++ < start) continue;
    if (files.count == RowsPerRead) {
      files.more = files.next < 0x300;
      break;
    }
    strcpy(files.names[files.count++], name);
    ++files.next;
  }
  f_closedir(&dir);
}

bool scriptSourceAvailable(int source)
{
  return source >= 0 && source <= MIXSRC_LAST_TELEM && isSourceAvailable(source);
}

bool scriptSetting(unsigned slot, unsigned field, SetupSetting& spec)
{
  if (slot >= MAX_SCRIPTS || !modelCustomScriptsEnabled()) return false;
  const auto& config = g_model.scriptsData[slot];
  const auto& io = scriptInputsOutputs[slot];
  switch (field) {
    case ScriptSelect: spec = {"Lua", 0, 0, 0, SetupAction}; return true;
    case ScriptFile: spec = {"Script", 0, 0, 0, SetupSource}; return true;
    case ScriptName: spec = {"Name", 0, 0, LEN_SCRIPT_NAME, SetupAction}; return true;
    case ScriptDelete:
      spec = {"Delete script", 0, 0, 1, SetupAction};
      return config.file[0] || config.name[0];
    default: break;
  }
  if (!config.file[0] || luaState != INTERPRETER_RUNNING) return false;
  if (field >= ScriptFirstOutput) {
    const unsigned i = field - ScriptFirstOutput;
    if (i >= MAX_SCRIPT_OUTPUTS || i >= io.outputsCount) return false;
    spec = {io.outputs[i].name ? io.outputs[i].name : "Output",
            calcRESXto1000(io.outputs[i].value), 0, 0, SetupReadOnly};
  } else {
    const unsigned i = field - ScriptFirstInput;
    if (i >= MAX_SCRIPT_INPUTS || i >= io.inputsCount) return false;
    const auto& input = io.inputs[i];
    const auto label = input.name ? input.name : "Input";
    if (input.type == INPUT_TYPE_SOURCE) {
      spec = {label, config.inputs[i].source, 0, MIXSRC_LAST_TELEM, SetupSource};
    } else {
      spec = {label, config.inputs[i].value + input.def, input.min, input.max, SetupNumber};
    }
  }
  return true;
}

unsigned scriptPageEnd(unsigned first)
{
  if (first < ScriptDetails) return MAX_SCRIPTS;
  if (first < ScriptFiles) return ScriptDetails + ((first - ScriptDetails) / ScriptStride + 1) * ScriptStride;
  if (first < ScriptSourceCursor) return first + scriptFiles.count;
  return ScriptSourceCursor + MIXSRC_LAST_TELEM + 1;
}

bool scriptRowAvailable(unsigned cursor)
{
  if (cursor >= ScriptSourceCursor) return scriptSourceAvailable(cursor - ScriptSourceCursor);
  if (cursor >= ScriptFiles) return true;
  const unsigned slot = cursor < ScriptDetails ? cursor : (cursor - ScriptDetails) / ScriptStride;
  const unsigned field = cursor < ScriptDetails ? ScriptSelect : ScriptFile + (cursor - ScriptDetails) % ScriptStride;
  SetupSetting spec{};
  return scriptSetting(slot, field, spec);
}

const char* scriptStatus(unsigned slot)
{
  for (unsigned i = 0; i < luaScriptsCount && i < MAX_SCRIPTS; ++i) {
    const auto& runtime = scriptInternalData[i];
    if (runtime.reference != SCRIPT_MIX_FIRST + slot) continue;
    switch (runtime.state) {
      case SCRIPT_OK: return "Running";
      case SCRIPT_NOFILE: return "File missing";
      case SCRIPT_SYNTAX_ERROR: return "Script error";
      case SCRIPT_PANIC: return "Interpreter error";
    }
  }
  return "Waiting for Lua";
}

void fillModelScriptRow(Row& row, unsigned cursor, unsigned first)
{
  if (cursor >= ScriptSourceCursor) {
    const auto source = cursor - ScriptSourceCursor;
    row.number(source);
    row.add(getSourceString(source));
    return;
  }
  if (cursor >= ScriptFiles) {
    const auto entry = cursor - first;
    row.number((scriptFiles.generation << 4) | entry);
    row.add(scriptFiles.names[entry][0] ? scriptFiles.names[entry] : "---");
    return;
  }
  const unsigned slot = cursor < ScriptDetails ? cursor : (cursor - ScriptDetails) / ScriptStride;
  const unsigned field = cursor < ScriptDetails ? ScriptSelect : ScriptFile + (cursor - ScriptDetails) % ScriptStride;
  SetupSetting spec{};
  if (!scriptSetting(slot, field, spec)) return;
  const auto& config = g_model.scriptsData[slot];
  row.number(field);
  row.number(slot);
  row.number(scriptRevision(slot));
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.signedNumber(spec.value);
  row.add(spec.label);
  row.number(spec.kind);
  row.signedNumber(spec.min);
  row.signedNumber(spec.max);
  row.number(spec.kind == SetupReadOnly ? field - ScriptFirstOutput : spec.mask);
  if (field == ScriptSelect || field == ScriptName) row.add(config.name, LEN_SCRIPT_NAME);
  if (field == ScriptSelect || field == ScriptFile) {
    row.add(config.file[0] ? config.file : "---", LEN_SCRIPT_FILENAME);
    if (field == ScriptSelect) row.add(config.file[0] ? scriptStatus(slot) : "Empty");
  } else if (spec.kind == SetupSource) {
    row.add(scriptSourceAvailable(spec.value) ? getSourceString(spec.value) : "Unavailable");
  }
}

uint8_t applyModelScriptEdit(const uint8_t (&request)[7])
{
  const unsigned slot = request[2] >> 4, field = request[2] & 15;
  const uint16_t raw = request[3] | uint16_t(request[4]) << 8;
  const uint16_t revision = request[5] | uint16_t(request[6]) << 8;
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (slot >= MAX_SCRIPTS || !modelCustomScriptsEnabled()) return Invalid;
  if (revision != scriptRevision(slot)) return Stale;
  auto& config = g_model.scriptsData[slot];
  auto& io = scriptInputsOutputs[slot];
  if (request[1] == ScriptNameMarker) {
    constexpr unsigned Parts = LEN_SCRIPT_NAME / 2;
    static struct {
      uint32_t model;
      unsigned slot;
      unsigned part;
      uint16_t revision;
      tmr10ms_t started;
      char name[LEN_SCRIPT_NAME];
    } staged{};
    const auto now = get_tmr10ms();
    if (!field) staged = {activeModelId(), slot, 0, revision, now, {}};
    if (field >= Parts || field != staged.part || slot != staged.slot || revision != staged.revision ||
        staged.model != activeModelId() || tmr10ms_t(now - staged.started) > 1000) return Stale;
    for (unsigned i = 0; i < 2; ++i) {
      const uint8_t c = raw >> (8 * i);
      if (c && (c < 32 || c > 126)) { staged = {}; return Invalid; }
      staged.name[2 * field + i] = c;
    }
    if (++staged.part < Parts) return Applied;
    bool ended = false;
    for (const char c : staged.name) {
      if (!c) ended = true;
      else if (ended) { staged = {}; return Invalid; }
    }
    memcpy(config.name, staged.name, LEN_SCRIPT_NAME);
    staged = {};
  } else if (field == ScriptFile || field == ScriptDelete) {
    const char* name = "";
    if (field == ScriptFile) {
      const unsigned entry = raw & 15;
      if (scriptFocus != int(slot) || raw >> 4 != scriptFiles.generation ||
          entry >= scriptFiles.count) return Stale;
      name = scriptFiles.names[entry];
      if (strncmp(config.file, name, LEN_SCRIPT_FILENAME) == 0) return Applied;
    } else if (raw != 1) {
      return Invalid;
    }
    clearStruct(config);
    clearStruct(io);
    memcpy(config.file, name, strlen(name));
    LUA_LOAD_MODEL_SCRIPT(slot);
  } else {
    SetupSetting spec{};
    const int value = int16_t(raw);
    if (field < ScriptFirstInput || field >= ScriptFirstOutput || !scriptSetting(slot, field, spec) ||
        value < spec.min || value > spec.max) return Invalid;
    const auto input = field - ScriptFirstInput;
    if (spec.kind == SetupSource) {
      if (!scriptSourceAvailable(value)) return Invalid;
      config.inputs[input].source = value;
    } else {
      const int delta = value - io.inputs[field - ScriptFirstInput].def;
      if (delta < INT16_MIN || delta > INT16_MAX) return Invalid;
      config.inputs[input].value = delta;
    }
  }
  storageDirty(EE_MODEL);
  return Applied;
}
#endif

bool hasRfBay(unsigned slot)
{
#if defined(HARDWARE_INTERNAL_MODULE)
  if (slot == 0) return true;
#endif
#if defined(HARDWARE_EXTERNAL_MODULE)
  if (slot == 1) return true;
#endif
  return false;
}

unsigned rfModule(unsigned slot) { return slot ? EXTERNAL_MODULE : INTERNAL_MODULE; }

bool rfTypeAvailable(unsigned slot, unsigned type)
{
  if (!hasRfBay(slot) || type >= MODULE_TYPE_COUNT) return false;
  return type == MODULE_TYPE_NONE ||
         (slot == 0 ? isInternalModuleAvailable(type) : isExternalModuleAvailable(type));
}

bool rfArmingSwitchAvailable(int value)
{
  return value >= SWSRC_FIRST && value <= SWSRC_LAST && isSwitchAvailableForArming(value);
}

bool rfFieldSpec(unsigned slot, unsigned field, SetupSetting& spec)
{
  if (!hasRfBay(slot)) return false;
  const auto bay = rfModule(slot);
  const auto& md = g_model.moduleData[bay];
  const auto choice = [&](const char* label, int value, int minimum, int maximum,
                          const char* const* labels) {
    spec = {label, value, minimum, maximum, SetupChoice, labels};
  };
  const auto number = [&](const char* label, int value, int minimum, int maximum, unsigned step = 1) {
    spec = {label, value, minimum, maximum, SetupNumber, nullptr, step};
  };
  if (field == RfMode) {
    spec = {"Mode", md.type, 0, MODULE_TYPE_MAX, SetupSource};
    return true;
  }
  if (isModuleNone(bay)) return false;
  switch (field) {
    case RfProtocol:
      if (isModuleXJT(bay))
        choice("Protocol", md.subType, MODULE_SUBTYPE_PXX1_ACCST_D16, MODULE_SUBTYPE_PXX1_LAST, STR_XJT_ACCST_RF_PROTOCOLS);
      else if (isModuleDSM2(bay))
        choice("Protocol", md.subType, DSM2_PROTO_LP45, DSM2_PROTO_DSMX, STR_DSM_PROTOCOLS);
#if defined(SBUS)
      else if (isModuleSBUS(bay))
        choice("Telemetry", md.subType, SBUS_PROTO_TLM_NONE, SBUS_PROTO_TLM_SPORT, STR_SBUS_PROTOCOLS);
#endif
#if defined(PPM)
      else if (isModulePPM(bay))
        choice("Telemetry", md.subType, PPM_PROTO_TLM_NONE, PPM_PROTO_TLM_SPORT, STR_PPM_PROTOCOLS);
#endif
      else if (isModuleR9MNonAccess(bay))
        choice("Region", md.subType, MODULE_SUBTYPE_R9M_FCC, MODULE_SUBTYPE_R9M_LAST, STR_R9M_REGION);
#if defined(PXX2)
      else if (isModuleISRM(bay))
        choice("Protocol", md.subType, MODULE_SUBTYPE_ISRM_PXX2_ACCESS, MODULE_SUBTYPE_ISRM_PXX2_ACCST_D16, STR_ISRM_RF_PROTOCOLS);
#endif
      else return false;
      break;
    case RfFirstChannel:
      if (isModuleDSMP(bay)) return false;
      number("First channel", md.channelsStart + 1, 1, MAX_OUTPUT_CHANNELS - sentModuleChannels(bay) + 1);
      break;
    case RfLastChannel: {
      const int first = md.channelsStart, last = first + sentModuleChannels(bay);
      int minimum = minModuleChannels(bay);
      int maximum = std::min<int>(MAX_OUTPUT_CHANNELS - first, maxModuleChannels(bay));
      if (isModulePXX2(bay)) {
        while (minimum <= maximum && !isPxx2IsrmChannelsCountAllowed(minimum - 8)) ++minimum;
        while (maximum >= minimum && !isPxx2IsrmChannelsCountAllowed(maximum - 8)) --maximum;
      }
      if (minimum >= maximum) {
        spec = {"Last channel", last, last, last, SetupReadOnly};
      } else {
        number("Last channel", last, first + minimum, first + maximum);
      }
      spec.mask = isModulePXX2(bay) ? 8 : 1;
      break;
    }
    case RfReceiverId:
      if (!isModuleModelIndexAvailable(bay)) return false;
      number("Receiver number", g_model.header.modelId[bay], 0, getMaxRxNum(bay));
      break;
    case RfFailsafe:
      if (!isModuleFailsafeAvailable(bay)) return false;
      choice("Failsafe", md.failsafeMode, 0, FAILSAFE_LAST, STR_VFAILSAFE);
      break;
#if defined(PPM)
    case RfPpmLength:
      if (!isModulePPM(bay)) return false;
      number("PPM frame length", md.ppm.frameLength * PPM_STEP_SIZE + PPM_DEF_PERIOD,
             125, 35 * PPM_STEP_SIZE + PPM_DEF_PERIOD, PPM_STEP_SIZE);
      break;
    case RfPpmDelay:
      if (!isModulePPM(bay)) return false;
      number("PPM pulse delay", md.ppm.delay * 50 + 300, 100, 800, 50);
      break;
    case RfPpmPolarity:
      if (!isModulePPM(bay)) return false;
      choice("PPM polarity", md.ppm.pulsePol, 0, 1, STR_PPM_POL);
      break;
#endif
#if defined(SBUS)
    case RfSbusRate:
      if (!isModuleSBUS(bay)) return false;
      number("SBUS refresh period", md.sbus.refreshRate * SBUS_STEPSIZE + SBUS_DEF_PERIOD,
             SBUS_MIN_PERIOD, SBUS_MAX_PERIOD, SBUS_STEPSIZE);
      break;
    case RfSbusInversion:
      if (!isModuleSBUS(bay)) return false;
      choice("SBUS inversion", md.sbus.noninverted, 0, 1, STR_SBUS_INVERSION_VALUES);
      break;
#endif
#if defined(CROSSFIRE)
    case RfCrsfBaud:
      if (!isModuleCrossfire(bay) || slot != 1) return false;
      choice("External module baud", CROSSFIRE_STORE_TO_INDEX(md.crsf.telemetryBaudrate),
             0, CROSSFIRE_MAX_EXTERNAL_BAUDRATE, STR_CRSF_BAUDRATE);
      break;
#if defined(HARDWARE_INTERNAL_MODULE)
    case RfInternalBaud:
      if (!isModuleCrossfire(bay) || slot != 0) return false;
      spec = {"Internal baud (radio hardware)", int(CROSSFIRE_BAUDRATES[
                CROSSFIRE_STORE_TO_INDEX(g_eeGeneral.internalModuleBaudrate)]), 0, 0, SetupReadOnly};
      break;
#endif
    case RfCrsfArming:
      if (!isModuleCrossfire(bay) || !CRSF_ELRS_MIN_VER(bay, 4, 0)) return false;
      choice("Arming mode", md.crsf.crsfArmingMode, ARMING_MODE_CH5, ARMING_MODE_SWITCH, STR_CRSF_ARMING_MODES);
      break;
    case RfCrsfSwitch:
      if (!isModuleCrossfire(bay) || !CRSF_ELRS_MIN_VER(bay, 4, 0) ||
          md.crsf.crsfArmingMode != ARMING_MODE_SWITCH) return false;
      spec = {"Arming switch", md.crsf.crsfArmingTrigger, SWSRC_FIRST, SWSRC_LAST, SetupSource};
      break;
#endif
    case RfGhostRaw:
      if (!isModuleGhost(bay)) return false;
      choice("Raw 12-bit channels", md.ghost.raw12bits, 0, 1, offOn);
      break;
    case RfR9mPower:
      if (!isModuleR9MNonAccess(bay)) return false;
      if (isModuleR9M_LBT(bay))
        choice("RF power", md.pxx.power, 0, R9M_LBT_POWER_MAX, STR_R9M_LBT_POWER_VALUES);
      else choice("RF power", md.pxx.power, 0, R9M_FCC_POWER_MAX, STR_R9M_FCC_POWER_VALUES);
      break;
    default:
      return false;
  }
  return true;
}

uint16_t rfRevision(unsigned slot)
{
  const auto bay = rfModule(slot);
  const uint8_t metadata[] = {uint8_t(g_model.header.modelId[bay]), g_model.trainerData.mode,
                            uint8_t(g_model.moduleData[rfModule(slot ^ 1)].type)};
  return rowRevision(g_model.moduleData[bay], slot) ^ rowRevision(metadata, RfEditMarker);
}

uint8_t applyRfEdit(const uint8_t (&request)[7])
{
  const unsigned slot = request[6], field = request[2] & 0x1f;
  const uint16_t revision = request[4] | uint16_t(request[5]) << 8;
  const unsigned packed = request[3] | (unsigned(request[2] >> 5) << 8);
  const int value = (packed & 0x400) ? int(packed) - 0x800 : int(packed);
  if (!hasRfBay(slot)) return Invalid;
  const auto bay = rfModule(slot);
  {
    MixerExclusion lock;
    uint8_t metric;
    if (modelMayBeLive() || getModuleMode(bay) != MODULE_MODE_NORMAL ||
        getRioRfLink(bay, metric) != RioRfNoMetric) return Live;
    if (revision != rfRevision(slot)) return Stale;
    SetupSetting spec{};
    if (!rfFieldSpec(slot, field, spec) || spec.kind == SetupReadOnly ||
        value < spec.min || value > spec.max) return Invalid;
    if (spec.value == value) return Applied;
    if (spec.kind == SetupNumber && field != RfLastChannel && (value - spec.min) % spec.mask) return Invalid;
    auto& md = g_model.moduleData[bay];
    switch (field) {
      case RfMode:
        if (!rfTypeAvailable(slot, value)) return Invalid;
        if (value == MODULE_TYPE_LEMON_DSMP && !restartModuleAsync(bay, 10)) return SaveFailed;
        setModuleType(bay, value, false);
        noteRioRfLink(bay, RioRfNoMetric, 0);
        break;
      case RfProtocol:
        if (isModuleXJT(bay)) {
          md.channelsStart = 0;
          md.channelsCount = defaultModuleChannels_M8(bay);
        }
        md.subType = value;
        break;
      case RfFirstChannel:
        md.channelsStart = value - 1;
        break;
      case RfLastChannel: {
        const int count = value - md.channelsStart - 8;
        if (isModulePXX2(bay) && !isPxx2IsrmChannelsCountAllowed(count)) return Invalid;
        md.channelsCount = count;
        if (isModulePPM(bay)) setDefaultPpmFrameLength(bay);
        break;
      }
      case RfReceiverId:
        g_model.header.modelId[bay] = value;
#if defined(CROSSFIRE)
        if (isModuleCrossfire(bay)) moduleState[bay].counter = CRSF_FRAME_MODELID;
#endif
        break;
      case RfFailsafe: md.failsafeMode = value; break;
      case RfPpmLength: md.ppm.frameLength = (value - PPM_DEF_PERIOD) / PPM_STEP_SIZE; break;
      case RfPpmDelay: md.ppm.delay = (value - 300) / 50; break;
      case RfPpmPolarity: md.ppm.pulsePol = value; break;
      case RfSbusRate: md.sbus.refreshRate = (value - SBUS_DEF_PERIOD) / SBUS_STEPSIZE; break;
      case RfSbusInversion: md.sbus.noninverted = value; break;
#if defined(CROSSFIRE)
      case RfCrsfBaud:
        if (!restartModuleAsync(bay, 10)) return SaveFailed;
        md.crsf.telemetryBaudrate = CROSSFIRE_INDEX_TO_STORE(value);
        break;
      case RfCrsfArming: md.crsf.crsfArmingMode = value; break;
      case RfCrsfSwitch:
        if (!rfArmingSwitchAvailable(value)) return Invalid;
        md.crsf.crsfArmingTrigger = value;
        break;
#endif
      case RfGhostRaw: md.ghost.raw12bits = value; break;
      case RfR9mPower: md.pxx.power = value; break;
      default: return Invalid;
    }
    if (field == RfMode || field == RfProtocol || field == RfR9mPower) {
      if (!isModuleNone(bay)) {
        md.channelsCount = limit<int>(minModuleChannels(bay), md.getChannelsCount(), maxModuleChannels(bay)) - 8;
        md.channelsStart = std::min<int>(md.channelsStart, MAX_OUTPUT_CHANNELS - sentModuleChannels(bay));
      }
    }
    pulsesModuleSettingsUpdate(bay);
    storageDirty(EE_MODEL);
  }
  if (field == RfReceiverId) modelCellManager.updateCurrentModelCell();
  return Applied;
}

unsigned rfPageEnd(unsigned first)
{
  if (first < RfInternalSpec) return 2;
  if (first < RfExternalSpec) return RfInternalSpec + RfFieldCount;
  if (first < RfInternalTypes) return RfExternalSpec + RfFieldCount;
  if (first < RfExternalTypes) return RfInternalTypes + MODULE_TYPE_COUNT;
  if (first < RfArmingSwitches) return RfExternalTypes + MODULE_TYPE_COUNT;
  return RfArmingSwitches + 2 * SWSRC_LAST + 1;
}

int rfSwitchChoice(unsigned cursor)
{
  const int index = cursor - RfArmingSwitches;
  return index <= SWSRC_LAST ? index : SWSRC_LAST - index;
}

bool rfRowAvailable(unsigned cursor)
{
  if (cursor < RfInternalSpec) return hasRfBay(cursor);
  if (cursor >= RfArmingSwitches) return rfArmingSwitchAvailable(rfSwitchChoice(cursor));
  if (cursor >= RfInternalTypes) {
    const bool external = cursor >= RfExternalTypes;
    return rfTypeAvailable(external, cursor - (external ? RfExternalTypes : RfInternalTypes));
  }
  const bool external = cursor >= RfExternalSpec;
  SetupSetting spec{};
  return rfFieldSpec(external, cursor - (external ? RfExternalSpec : RfInternalSpec), spec);
}

void fillRfRow(Row& row, unsigned cursor)
{
  if (cursor < RfInternalSpec) {
    row.number(cursor);
    return;
  }
  if (cursor >= RfArmingSwitches) {
    const int value = rfSwitchChoice(cursor);
    row.signedNumber(value);
    row.add(value ? getSwitchPositionName(value) : "None", 40);
    return;
  }
  if (cursor >= RfInternalTypes) {
    const auto type = cursor - (cursor >= RfExternalTypes ? RfExternalTypes : RfInternalTypes);
    row.number(type);
    row.add(STR_MODULE_PROTOCOLS[type], 40);
    return;
  }
  const unsigned slot = cursor >= RfExternalSpec;
  const unsigned field = cursor - (slot ? RfExternalSpec : RfInternalSpec);
  SetupSetting spec{};
  if (!rfFieldSpec(slot, field, spec)) return;
  row.number(field);
  row.number(slot);
  row.number(rfRevision(slot));
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.signedNumber(spec.value);
  row.add(spec.label, 40);
  row.number(spec.kind);
  row.signedNumber(spec.min);
  row.signedNumber(spec.max);
  row.number(spec.mask);
  if (spec.kind == SetupChoice) {
    for (int i = spec.min; i <= spec.max; ++i) row.add(spec.labels[i - spec.min], 40);
  } else if (field == RfMode) {
    row.add(spec.value < MODULE_TYPE_COUNT ? STR_MODULE_PROTOCOLS[spec.value] : "", 40);
    row.number(slot ? RfExternalTypes : RfInternalTypes);
  } else if (field == RfCrsfSwitch) {
    row.add(spec.value ? getSwitchPositionName(spec.value) : "None", 40);
    row.number(RfArmingSwitches);
  } else if (field == RfPpmLength || field == RfSbusRate) {
    row.add("0.1 ms");
  } else if (field == RfPpmDelay) {
    row.add("µs");
  } else if (field == RfInternalBaud) {
    row.add("baud");
  }
}

bool trainerFieldSpec(unsigned field, SetupSetting& spec)
{
  const auto& trainer = g_model.trainerData;
  if (field == TrainerModeField) {
    spec = {"Mode", trainer.mode, TRAINER_MODE_MIN(), TRAINER_MODE_MAX(), SetupSource};
    return true;
  }
  // EdgeTX's model Trainer page exposes these fields in jack slave mode.
  if (trainer.mode != TRAINER_MODE_SLAVE) return false;
  switch (field) {
    case TrainerFirstChannel:
      spec = {"First channel", trainer.channelsStart + 1, 1,
              MAX_OUTPUT_CHANNELS - (trainer.channelsCount + 8) + 1, SetupNumber, nullptr, 1};
      break;
    case TrainerLastChannel:
      spec = {"Last channel", trainer.channelsStart + trainer.channelsCount + 8,
              trainer.channelsStart + MIN_TRAINER_CHANNELS,
              std::min<int>(MAX_OUTPUT_CHANNELS, trainer.channelsStart + MAX_TRAINER_CHANNELS),
              SetupNumber, nullptr, 1};
      break;
    case TrainerFrameLength:
      spec = {"PPM frame length", trainer.frameLength * PPM_STEP_SIZE + PPM_DEF_PERIOD,
              125, 35 * PPM_STEP_SIZE + PPM_DEF_PERIOD, SetupNumber, nullptr, PPM_STEP_SIZE};
      break;
    case TrainerPulseDelay:
      spec = {"PPM pulse delay", trainer.delay * 50 + 300, 100, 800, SetupNumber, nullptr, 50};
      break;
    case TrainerPolarity:
      spec = {"PPM polarity", trainer.pulsePol, 0, 1, SetupChoice, STR_PPM_POL};
      break;
    default:
      return false;
  }
  return true;
}

uint16_t trainerRevision()
{
  const uint8_t exType = g_model.moduleData[EXTERNAL_MODULE].type;
  return rowRevision(g_model.trainerData, TrainerEditMarker) ^ rowRevision(exType, 0);
}

uint8_t applyTrainerEdit(const uint8_t (&request)[7])
{
  const unsigned field = request[2] & 0x1f;
  const uint16_t revision = request[4] | uint16_t(request[5]) << 8;
  const unsigned packed = request[3] | (unsigned(request[2] >> 5) << 8);
  const int value = (packed & 0x400) ? int(packed) - 0x800 : int(packed);
  MixerExclusion lock;
  if (modelMayBeLive()) return Live;
  if (request[6] || revision != trainerRevision()) return Stale;
  SetupSetting spec{};
  if (!trainerFieldSpec(field, spec) || value < spec.min || value > spec.max) return Invalid;
  if (spec.kind == SetupNumber && (value - spec.min) % spec.mask) return Invalid;
  if (spec.value == value) return Applied;
  auto& trainer = g_model.trainerData;
  switch (field) {
    case TrainerModeField:
      if (!isTrainerModeAvailable(value)) return Invalid;
      // The serial Bluetooth manager handles changes of role. Keep the
      // existing Anchor session for modes that do not change that role.
      trainer.mode = value;
      trainerSetTimer(0);
      break;
    case TrainerFirstChannel:
      trainer.channelsStart = value - 1;
      break;
    case TrainerLastChannel:
      trainer.channelsCount = value - trainer.channelsStart - 8;
      setDefaultPpmFrameLengthTrainer();
      break;
    case TrainerFrameLength: trainer.frameLength = (value - PPM_DEF_PERIOD) / PPM_STEP_SIZE; break;
    case TrainerPulseDelay: trainer.delay = (value - 300) / 50; break;
    case TrainerPolarity: trainer.pulsePol = value; break;
    default: return Invalid;
  }
  storageDirty(EE_MODEL);
  return Applied;
}

unsigned trainerPageEnd(unsigned first)
{
  if (first < TrainerSpec) return 1;
  if (first < TrainerModes) return TrainerSpec + TrainerFieldCount;
  return TrainerModes + TRAINER_MODE_MAX() + 1;
}

bool trainerRowAvailable(unsigned cursor)
{
  if (cursor < TrainerSpec) return cursor == 0;
  if (cursor >= TrainerModes)
    return cursor < trainerPageEnd(cursor) && isTrainerModeAvailable(cursor - TrainerModes);
  SetupSetting spec{};
  return trainerFieldSpec(cursor - TrainerSpec, spec);
}

void fillTrainerRow(Row& row, unsigned cursor)
{
  if (cursor < TrainerSpec) {
    row.number(0);
    return;
  }
  if (cursor >= TrainerModes) {
    const auto mode = cursor - TrainerModes;
    row.number(mode);
    row.add(STR_VTRAINERMODES[mode], 40);
    return;
  }
  const unsigned field = cursor - TrainerSpec;
  SetupSetting spec{};
  if (!trainerFieldSpec(field, spec)) return;
  row.number(field);
  row.number(0);
  row.number(trainerRevision());
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.signedNumber(spec.value);
  row.add(spec.label, 40);
  row.number(spec.kind);
  row.signedNumber(spec.min);
  row.signedNumber(spec.max);
  row.number(spec.mask);
  if (field == TrainerModeField) {
    row.add(spec.value <= TRAINER_MODE_MAX() ? STR_VTRAINERMODES[spec.value] : "", 40);
    row.number(TrainerModes);
  } else if (field == TrainerPolarity) {
    for (int i = spec.min; i <= spec.max; ++i) row.add(spec.labels[i - spec.min], 40);
  } else if (field == TrainerFrameLength) {
    row.add("0.1 ms");
  } else if (field == TrainerPulseDelay) {
    row.add("µs");
  }
}


#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
struct ImageChoices {
  char names[RowsPerRead][LEN_BITMAP_NAME + 1];
  unsigned count = 0;
  unsigned next = 0;
  unsigned generation = 0;
  bool more = false;
};
ImageChoices modelImages;
struct StagedModelName {
  char name[LEN_MODEL_NAME] = {};
  uint32_t model = 0;
  uint16_t revision = 0;
  unsigned next = 0;
  tmr10ms_t started = 0;
};
StagedModelName stagedModelName;

uint16_t metadataRevision()
{
  const auto model = activeModelId();
  uint16_t rev = model ^ (model >> 16);
  rev ^= rowRevision(g_model.header.name, MetadataEditMarker);
  rev ^= rowRevision(g_model.header.bitmap, MetadataImage);
  rev ^= rowRevision(g_model.header.labels, MetadataLabel);
  for (const auto& label : modelCellManager.getLabels()) {
    for (unsigned char c : label) rev = uint16_t((rev ^ c) * 251u);
    rev = uint16_t((rev ^ 0xffu) * 251u);
  }
  return rev;
}

void loadModelImages(unsigned start)
{
  modelImages.count = 0;
  modelImages.next = start;
  modelImages.more = false;
  modelImages.generation = (modelImages.generation + 1) & 0xfff;
  if (!sdMounted() || usbPluggedInStorageMode()) return;
  if (!start) {
    modelImages.names[modelImages.count++][0] = 0;
    modelImages.next = 1;
  }
  DIR dir;
  if (f_opendir(&dir, BITMAPS_PATH) != FR_OK) return;
  FILINFO info;
  unsigned index = 1;
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
    if ((info.fattrib & (AM_HID | AM_SYS | AM_DIR)) || info.fname[0] == '.') continue;
    uint8_t len, extLen;
    auto ext = getFileExtension(info.fname, 0, 0, &len, &extLen);
    if (!ext || !isExtensionMatching(ext, BITMAPS_EXT) || len <= extLen ||
        len - extLen > LEN_BITMAP_NAME) continue;
    if (index++ < start) continue;
    if (modelImages.count == RowsPerRead) {
      modelImages.more = modelImages.next < MetadataLimit - MetadataImages;
      break;
    }
    auto& name = modelImages.names[modelImages.count++];
    memcpy(name, info.fname, len - extLen);
    name[len - extLen] = 0;
    ++modelImages.next;
  }
  f_closedir(&dir);
}

unsigned metadataEnd(unsigned first)
{
  if (!first) return 1;
  if (first >= MetadataImages) return MetadataImages + modelImages.count;
  return 1 + std::min<unsigned>(MetadataImages - 1, modelCellManager.getLabels().size());
}

void fillMetadataRow(Row& row, unsigned index)
{
  row.number(metadataRevision());
  if (!index) {
    row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
    row.add(g_model.header.name, LEN_MODEL_NAME);
    row.number(LEN_MODEL_NAME);
    row.add(g_model.header.bitmap, LEN_BITMAP_NAME);
    row.add(g_model.header.labels, LABELS_LENGTH);
  } else if (index < MetadataImages) {
    const auto& label = modelCellManager.getLabels()[index - 1];
    auto* cell = modelCellManager.getCurrentModel();
    row.number(index - 1);
    row.add(label.c_str(), 100);
    row.number(cell && cell->hasLabel(label));
  } else {
    const unsigned slot = index - MetadataImages;
    row.number((modelImages.generation << 4) | slot);
    row.add(modelImages.names[slot], LEN_BITMAP_NAME);
  }
}

uint8_t applyMetadataEdit(const uint8_t (&request)[7])
{
  unsigned field = request[2];
  uint16_t value = request[3] | uint16_t(request[4]) << 8;
  uint16_t revision = request[5] | uint16_t(request[6]) << 8;
  auto* cell = modelCellManager.getCurrentModel();
  if (!cell) return Invalid;
  if (modelMayBeLive()) return Live;
  if (metadataRevision() != revision) return Stale;
  if (field < MetadataNameParts) {
    const auto now = get_tmr10ms();
    auto& edit = stagedModelName;
    if (!field) {
      edit = {};
      edit.model = activeModelId();
      edit.revision = revision;
      edit.started = now;
    }
    if (field != edit.next || edit.model != activeModelId() ||
        edit.revision != revision || tmr10ms_t(now - edit.started) > 1000) {
      edit = {};
      return Stale;
    }
    for (unsigned offset = 0; offset < 2 && field * 2 + offset < LEN_MODEL_NAME; ++offset) {
      const uint8_t c = value >> (offset * 8);
      if (c && (c < ' ' || c > '~')) {
        edit = {};
        return Invalid;
      }
      edit.name[field * 2 + offset] = c;
    }
    if (++edit.next < MetadataNameParts) return Applied;
    // Reject ambiguous data after the first terminator.
    bool ended = false;
    for (const char c : edit.name) {
      if (!c) ended = true;
      else if (ended) { edit = {}; return Invalid; }
    }
    {
      MixerExclusion lock;
      if (modelMayBeLive() || metadataRevision() != revision) { edit = {}; return Stale; }
      memcpy(g_model.header.name, edit.name, sizeof(edit.name));
    }
    edit = {};
    modelCellManager.updateCurrentModelCell();
  } else if (field == MetadataLabel) {
    const auto index = value & 0x7fff;
    const bool selected = value & 0x8000;
    const auto& labels = modelCellManager.getLabels();
    if (unsigned(index) >= labels.size()) return Stale;
    const auto label = labels[index];
    if (selected == cell->hasLabel(label)) return Applied;
    if (selected) {
      if (modelCellManager.addLabelToModel(label, cell, true)) return Invalid;
    } else {
      modelCellManager.removeLabelFromModel(label, cell);
    }
  } else if (field == MetadataImage) {
    const unsigned slot = value & 0xf;
    if (value >> 4 != modelImages.generation || slot >= modelImages.count) return Stale;
    const auto* name = modelImages.names[slot];
    if (*name && !isFilePatternAvailable(BITMAPS_PATH, name, BITMAPS_EXT)) return Stale;
    {
      MixerExclusion lock;
      if (modelMayBeLive() || metadataRevision() != revision) return Stale;
      strncpy(g_model.header.bitmap, name, LEN_BITMAP_NAME);
    }
    modelCellManager.updateCurrentModelCell();
  } else {
    return Invalid;
  }
  storageDirty(EE_MODEL);
  return Applied;
}
#endif


#if defined(USBJ_EX)
enum JoystickField : uint8_t {
  JoystickMode = 1, JoystickInterface, JoystickCutout, JoystickChannels,
  JoystickApply, JoystickChannelMode, JoystickInversion, JoystickButtonMode,
  JoystickPositions, JoystickButton, JoystickAxis, JoystickSim,
  JoystickClear, JoystickCollision
};
static_assert(JoystickChannel + JoystickRowsPerChannel * USBJ_MAX_JOYSTICK_CHANNELS <= JoystickRoute);
constexpr const char* joystickConflicts[] = {"None", STR_USBJOYSTICK_BTN_COLLISION,
                                            STR_USBJOYSTICK_AXIS_COLLISION};

uint16_t joystickRevision()
{
  const uint8_t mode[] = {g_model.usbJoystickExtMode, g_model.usbJoystickIfMode,
                          g_model.usbJoystickCircularCut};
  const auto model = activeModelId();
  return rowRevision(mode, JoystickEditMarker) ^
         rowRevision(g_model.usbJoystickCh, JoystickChannelMode) ^ model ^ (model >> 16);
}

unsigned joystickPageEnd(unsigned first)
{
  if (first < JoystickChannel) return JoystickApply;
  return JoystickChannel + ((first - JoystickChannel) / JoystickRowsPerChannel + 1) *
         JoystickRowsPerChannel;
}

unsigned joystickFieldAt(unsigned cursor, unsigned& channel)
{
  channel = 0;
  if (cursor < JoystickChannel) return cursor + 1;
  channel = (cursor - JoystickChannel) / JoystickRowsPerChannel;
  if (channel >= USBJ_MAX_JOYSTICK_CHANNELS) return 0;
  const auto& config = *usbJChAddress(channel);
  switch ((cursor - JoystickChannel) % JoystickRowsPerChannel) {
    case 0: return JoystickChannelMode;
    case 1: return JoystickInversion;
    case 2:
      switch (config.mode) {
        case USBJOYS_CH_BUTTON: return JoystickButtonMode;
        case USBJOYS_CH_AXIS: return JoystickAxis;
        case USBJOYS_CH_SIM: return JoystickSim;
        default: return 0;
      }
    case 3: return JoystickPositions;
    case 4: return JoystickButton;
    case 5: return JoystickClear;
    case 6: return JoystickCollision;
    default: return 0;
  }
}

bool joystickSetting(unsigned field, unsigned channel, SetupSetting& spec)
{
  if (field == JoystickMode) {
    spec = {STR_USBJOYSTICK_EXTMODE, g_model.usbJoystickExtMode, 0, 1,
            SetupChoice, STR_VUSBJOYSTICK_EXTMODE};
    return channel == 0;
  }
  if (!usbJoystickExtMode() || channel >= USBJ_MAX_JOYSTICK_CHANNELS) return false;
  const auto& config = *usbJChAddress(channel);
  switch (field) {
    case JoystickInterface:
      spec = {STR_USBJOYSTICK_IF_MODE, g_model.usbJoystickIfMode, 0, USBJOYS_LAST,
              SetupChoice, STR_VUSBJOYSTICK_IF_MODE};
      return channel == 0;
    case JoystickCutout:
      spec = {STR_USBJOYSTICK_CIRC_COUTOUT, g_model.usbJoystickCircularCut, 0, USBJOYS_CC_LAST,
              SetupChoice, STR_VUSBJOYSTICK_CIRC_COUTOUT};
      return channel == 0;
    case JoystickChannels:
      spec = {"Channel settings", USBJ_MAX_JOYSTICK_CHANNELS, 0, USBJ_MAX_JOYSTICK_CHANNELS,
              SetupAction};
      return channel == 0;
    case JoystickApply:
      spec = {"Apply changes", 1, 1, 1, SetupAction};
      return channel == 0 && usbJoystickActive();
    case JoystickChannelMode:
      spec = {STR_USBJOYSTICK_CH_MODE, config.mode, 0, USBJOYS_CH_LAST,
              SetupChoice, STR_VUSBJOYSTICK_CH_MODE};
      return true;
    case JoystickInversion:
      spec = {STR_USBJOYSTICK_CH_INVERSION, config.inversion, 0, 1, SetupChoice, offOn};
      return true;
    case JoystickButtonMode:
      spec = {STR_USBJOYSTICK_CH_BTNMODE, config.param, 0, USBJOYS_BTN_MODE_LAST,
              SetupChoice, STR_VUSBJOYSTICK_CH_BTNMODE};
      return config.mode == USBJOYS_CH_BUTTON;
    case JoystickPositions:
      spec = {STR_USBJOYSTICK_CH_SWPOS, config.switch_npos, 0, 7,
              config.param == USBJOYS_BTN_MODE_SW_EMU || config.param == USBJOYS_BTN_MODE_DELTA
                  ? SetupReadOnly : SetupChoice, STR_VUSBJOYSTICK_CH_SWPOS};
      return config.mode == USBJOYS_CH_BUTTON;
    case JoystickButton:
      spec = {STR_USBJOYSTICK_CH_BTNNUM, config.btn_num, 0, USBJ_BUTTON_SIZE - 1, SetupNumber};
      return config.mode == USBJOYS_CH_BUTTON;
    case JoystickAxis:
      spec = {STR_USBJOYSTICK_CH_AXIS, config.param, 0, USBJOYS_AXIS_LAST, SetupChoice, STR_VUSBJOYSTICK_CH_AXIS};
      return config.mode == USBJOYS_CH_AXIS;
    case JoystickSim:
      spec = {STR_USBJOYSTICK_CH_SIM, config.param, 0, USBJOYS_SIM_LAST, SetupChoice, STR_VUSBJOYSTICK_CH_SIM};
      return config.mode == USBJOYS_CH_SIM;
    case JoystickClear:
      spec = {STR_CLEAR, 1, 1, 1, SetupAction};
      return config.mode != USBJOYS_CH_NONE || config.inversion || config.param ||
             config.btn_num || config.switch_npos;
    case JoystickCollision: {
      const int conflict = isUSBBtnNumCollision(channel) ? 1 :
                           isUSBAxisCollision(channel) || isUSBSimCollision(channel) ? 2 : 0;
      spec = {"Mapping conflict", conflict, 0, 2, SetupReadOnly, joystickConflicts};
      return conflict != 0;
    }
    default: return false;
  }
}

void fillJoystickRow(Row& row, unsigned cursor)
{
  unsigned channel;
  const auto field = joystickFieldAt(cursor, channel);
  SetupSetting spec{};
  if (!joystickSetting(field, channel, spec)) return;
  row.number(field);
  row.number(channel);
  row.number(joystickRevision());
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.signedNumber(spec.value);
  row.add(spec.label, 40);
  row.number(spec.kind);
  row.signedNumber(spec.min);
  row.signedNumber(spec.max);
  row.number(0xffffu);
  if (spec.kind == SetupChoice) {
    for (int i = spec.min; i <= spec.max; ++i) row.add(spec.labels[i - spec.min]);
  } else if (spec.kind == SetupReadOnly && spec.labels) {
    row.add(spec.labels[spec.value - spec.min], 48);
  }
}

uint8_t applyJoystickEdit(const uint8_t (&request)[7])
{
  unsigned field = request[2], channel = request[3];
  unsigned value = request[4];
  const uint16_t revision = request[5] | uint16_t(request[6]) << 8;
  {
    MixerExclusion lock;
    if (modelMayBeLive()) return Live;
    if (revision != joystickRevision()) return Stale;
    SetupSetting spec{};
    if (!joystickSetting(field, channel, spec) || field == JoystickChannels ||
        spec.kind == SetupReadOnly || value < unsigned(spec.min) || value > unsigned(spec.max))
      return Invalid;
    if (field != JoystickApply && field != JoystickClear && value == unsigned(spec.value)) return Applied;
    auto& config = *usbJChAddress(channel);
    switch (field) {
      case JoystickMode: g_model.usbJoystickExtMode = value; break;
      case JoystickInterface: g_model.usbJoystickIfMode = value; break;
      case JoystickCutout: g_model.usbJoystickCircularCut = value; break;
      case JoystickChannelMode:
        config.mode = value;
        if ((value == USBJOYS_CH_AXIS && config.param > USBJOYS_AXIS_LAST) ||
            (value == USBJOYS_CH_SIM && config.param > USBJOYS_SIM_LAST) ||
            (value == USBJOYS_CH_BUTTON && config.param > USBJOYS_BTN_MODE_LAST)) config.param = 0;
        if (value == USBJOYS_CH_BUTTON && config.param == USBJOYS_BTN_MODE_SW_EMU) config.switch_npos = 0;
        if (value == USBJOYS_CH_BUTTON && config.param == USBJOYS_BTN_MODE_DELTA) config.switch_npos = 1;
        break;
      case JoystickInversion: config.inversion = value; break;
      case JoystickButtonMode:
        config.param = value;
        if (value == USBJOYS_BTN_MODE_SW_EMU) config.switch_npos = 0;
        if (value == USBJOYS_BTN_MODE_DELTA) config.switch_npos = 1;
        break;
      case JoystickPositions: config.switch_npos = value; break;
      case JoystickButton: config.btn_num = value; break;
      case JoystickAxis:
      case JoystickSim: config.param = value; break;
      case JoystickClear: config = {}; break;
      case JoystickApply: break;
      default: return Invalid;
    }
    if (field != JoystickApply) storageDirty(EE_MODEL);
  }
  if (field == JoystickApply) onUSBJoystickModelChanged();
  return Applied;
}
#endif

uint8_t applyEdit(const uint8_t (&request)[7])
{
#if defined(LUA_MODEL_SCRIPTS)
  if (request[0] == 0xff && (request[1] == ScriptEditMarker || request[1] == ScriptNameMarker))
    return applyModelScriptEdit(request);
#endif
#if defined(FUNCTION_SWITCHES)
  if (request[0] == 0xff && (request[1] == FunctionSwitchEditMarker || request[1] == FunctionSwitchNameMarker))
    return applyFunctionSwitchEdit(request);
#endif
#if defined(HELI)
  if (request[0] == 0xff && request[1] == HeliEditMarker)
    return applyHeliEdit(request);
#endif
#if defined(USBJ_EX)
  if (request[0] == 0xff && request[1] == JoystickEditMarker)
    return applyJoystickEdit(request);
#endif
#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
  if (request[0] == 0xff && request[1] == MetadataEditMarker)
    return applyMetadataEdit(request);
#endif
#if defined(GVARS)
  if (request[0] == 0xff && (request[1] & 0xf0) == GVarEditMarker)
    return applyGVarEdit(request);
#endif
  if (request[0] == 0xff && request[1] == TrainerEditMarker)
    return applyTrainerEdit(request);
  if (request[0] == 0xff && request[1] == RfEditMarker)
    return applyRfEdit(request);
  if (request[0] == 0xff && request[1] == SetupEditMarker)
    return applySetupEdit(request);
  if (request[0] == 0xff && (request[1] & 0xf0) == TimerEditMarker)
    return applyTimerEdit(request);
  if (request[0] == 0xff && (request[1] & 0xf0) == FlightEditMarker)
    return applyFlightEdit(request);
  if (request[0] == 0xff && (request[1] & 0xf0) == SpecialEdit)
    return applySpecialEdit(request);
  if (request[0] == 0xff && (request[1] & 0xe0) == LogicalEdit)
    return applyLogicalEdit(request);
  if (request[0] == 0xff && (request[1] & ~CurveEditMask) == CurveEditMarker)
    return applyCurveEdit(request);
#if defined(GUI) && defined(COLORLCD)
  if (request[0] == 0xff && (request[1] & 0xf0) == 0xe0)
    return applyLineCommand(request);
#endif
  if ((request[0] & 0xc0) == OutputFieldEdit && (request[1] & SensorFieldEdit))
    return applySensorFieldEdit(request);
  if ((request[0] & 0xc0) == OutputFieldEdit) return applyOutputFieldEdit(request);
  if ((request[0] & 0xc0) == MixFieldEdit)
    return request[1] & InputFieldFlag ? applyInputFieldEdit(request) : applyMixFieldEdit(request);
  const bool mix = request[0] & MixEditFlag;
  const uint32_t tail = uint32_t(request[3]) | (uint32_t(request[4]) << 8) |
                        (uint32_t(request[5]) << 16) | (uint32_t(request[6]) << 24);
  unsigned index = request[0];
  int weight = int8_t(request[1]);
  int offset = int8_t(request[2]);
  uint32_t revision = tail;
  if (mix) {
    // Keep the same seven-byte BLE/UART message. Two signed ten-bit
    // values consume the low four bits of request[3]; the remaining
    // 28 bits carry the snapshot revision.
    const uint32_t values = uint32_t(request[1]) | (uint32_t(request[2]) << 8) |
                            ((tail & 0x0f) << 16);
    const int w = values & 0x3ff;
    const int o = values >> 10;
    weight = (w & 0x200) ? w - 1024 : w;
    offset = (o & 0x200) ? o - 1024 : o;
    index &= MixSlotMask;
    revision >>= 4;
    if ((request[0] & 0x40) ||
        (weight != KeepMixPercent && (weight < MIX_WEIGHT_MIN || weight > MIX_WEIGHT_MAX)) ||
        (offset != KeepMixPercent && (offset < MIX_OFFSET_MIN || offset > MIX_OFFSET_MAX)))
      return Invalid;
  } else if ((weight != KeepInputPercent && !isInputPercent(weight)) ||
             (offset != KeepInputPercent && !isInputPercent(offset))) {
    return Invalid;
  }

  bool changed = false;
  EditResult result;
  {
    MixerExclusion lock;
    if (modelMayBeLive()) return Live;
    if (mix) {
      if (index >= MAX_MIXERS) return Stale;
      auto& line = *mixAddress(index);
      auto updated = line;
      result = applyLineEdit(updated, mixLineExists(line), index, revision, MixRevisionMask,
                             weight, offset, KeepMixPercent, changed);
      if (result == Applied && !mixLineExists(updated)) return Invalid;
      if (changed) line = updated;
    } else {
      if (index >= MAX_EXPOS) return Stale;
      auto& line = *expoAddress(index);
      result = applyLineEdit(line, EXPO_VALID(&line), index, revision, UINT32_MAX,
                             weight, offset, KeepInputPercent, changed);
    }
  }
  if (changed) storageDirty(EE_MODEL);
  return result;
}

uint8_t applyAndSaveEdit(const uint8_t (&request)[7])
{
  if (!sdMounted() || usbPluggedInStorageMode()) return StorageUnavailable;
  const auto result = applyEdit(request);
#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
  if (request[0] == 0xff && request[1] == MetadataEditMarker) {
    if (result != Applied || unsigned(request[2]) + 1 < MetadataNameParts) return result;
    storageCheck(true);
    return storageDirtyMsk & (EE_MODEL | EE_LABELS) ? SaveFailed : Applied;
  }
#endif
#if defined(LUA_MODEL_SCRIPTS)
  if (request[0] == 0xff && request[1] == ScriptNameMarker &&
      (request[2] & 0x0f) + 1 < LEN_SCRIPT_NAME / 2) return result;
#endif
  if (result != Applied || !(storageDirtyMsk & EE_MODEL)) return result;
  const int flightField = request[2] & 0x3f;
  if (request[0] == 0xff && (request[1] & 0xf0) == FlightEditMarker &&
      flightField >= FlightName && flightField < FlightName + int(FlightNameParts) - 1) return result;
  if ((request[0] & 0xc0) == MixFieldEdit) {
    const auto field = request[1];
    if (field == MixNameBegin || field == MixNameMiddle ||
        ((field & InputFieldFlag) && inputNameStage(InputField(field & ~InputFieldFlag)))) return result;
  }

  // Deferred model writes pause while USB Serial is attached.
  storageCheck(true);
  return storageDirtyMsk & EE_MODEL ? SaveFailed : Applied;
}

template <typename Line>
void addEditFields(Row& row, const Line& line, uint8_t index, uint32_t revisionMask)
{
  row.number(index);
  row.number(rowRevision(line, index) & revisionMask);
  row.number((sourceNumber(line.weight).isSource ? 0 : 1) | (sourceNumber(line.offset).isSource ? 0 : 2));
}

void fillInputOrMix(Row& row, mixsrc_t group, mixsrc_t source,
                   const char* name, uint16_t weight, uint16_t offset,
                   swsrc_t sw, const CurveRef& curve, uint16_t flightModes)
{
  char text[48];
  row.add(getSourceString(group));
  row.add(getSourceString(source));
  row.add(name, LEN_EXPOMIX_NAME);
  row.add(getValueOrSrcVarString(text, sizeof(text), weight, 0, "%"));
  row.add(getValueOrSrcVarString(text, sizeof(text), offset, 0, "%"));
  row.add(!sw ? "" : getSwitchPositionName(text, sw));
  text[0] = '\0';
  row.add(curve.value != 0
          ? getCurveRefString(text, sizeof(text), curve) : "");
  row.number(flightModes);
}

unsigned pageSize(uint8_t page)
{
  switch (page) {
    case Catalog: return std::min<size_t>(modelCellManager.size(), UINT16_MAX);
    case Inputs: return MAX_EXPOS;
    case Mixes: return getMixCount();
    case Outputs: return MAX_OUTPUT_CHANNELS;
    case Telemetry: return MAX_TELEMETRY_SENSORS;
    case Curves: return modelCurvesEnabled() ? MAX_CURVES : 0;
    case LogicalSwitches: return modelLSEnabled() ? MAX_LOGICAL_SWITCHES : 0;
    case SpecialFunctions: return modelSFEnabled() ? MAX_SPECIAL_FUNCTIONS : 0;
    case FlightModePage: return modelFMEnabled() ? MAX_FLIGHT_MODES : 0;
    case TimerPage: return TIMERS;
#if defined(GVARS)
    case GlobalVariables: return modelGVEnabled() ? MAX_GVARS : 0;
#endif
    default: return 0;
  }
}

bool rowAvailable(uint8_t page, uint16_t index)
{
  switch (page) {
    case Inputs: return EXPO_VALID(expoAddress(index));
    case Mixes: return mixLineExists(*mixAddress(index));
    case Telemetry: return g_model.telemetrySensors[index].isAvailable();
    case Curves: return validCurve(index);
#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
    case ModelMetadata: return true;
#endif
#if defined(USBJ_EX)
    case UsbJoystickPage: {
      unsigned channel;
      auto field = joystickFieldAt(index, channel);
      SetupSetting spec{};
      return joystickSetting(field, channel, spec);
    }
#endif
#if defined(HELI)
    case HeliPage: return modelHeliEnabled() &&
        (index < HeliCount || (index >= HeliSourceStart && heliSourceAvailable(index - HeliSourceStart)));
#endif
#if defined(FUNCTION_SWITCHES)
    case FunctionSwitchPage: {
      unsigned slot;
      const auto field = fsFieldAt(index, slot);
      SetupSetting spec{};
      return fsSetting(field, slot, spec);
    }
#endif
#if defined(GUI) && defined(COLORLCD)
    case ModelNotes: return index >= notesBatch.first && index < notesBatch.end;
#endif
#if defined(LUA_MODEL_SCRIPTS)
    case ModelScripts: return scriptRowAvailable(index);
#endif
    case ModelSetupPage: return setupRowAvailable(index);
    case RfModules: return rfRowAvailable(index);
    case TrainerPage: return trainerRowAvailable(index);
    default: return true;
  }
}

void fillInputSpec(Row& row, uint8_t index, bool detailed)
{
  const auto& line = *expoAddress(index);
  row.number(rowRevision(line, index) & 0xffffffu);
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.add(getSourceString(line.srcRaw));
  row.add(line.swtch ? getSwitchPositionName(line.swtch) : "");
  row.number(line.mode);
  row.signedNumber(line.trimSource);
  row.number(mixFlightModeMask());
  row.number(line.flightModes & mixFlightModeMask());
  for (unsigned side = 1; side <= 3; ++side) row.add(STR_VCURVEFUNC[3 - side]);
  if (detailed) {
    row.add(g_model.inputNames[line.chn], LEN_INPUT_NAME);
    row.add(line.name, LEN_EXPOMIX_NAME);
    row.number(LEN_INPUT_NAME);
    row.number(LEN_EXPOMIX_NAME);
    row.number(inputNameRevision(line, index));
    row.number(line.curve.type);
    row.number(maxMixCurveType());
    const auto value = sourceNumber(line.curve.value);
    row.signedNumber(value.value);
    row.number(value.isSource);
    char text[48];
    row.add(getCurveRefString(text, sizeof(text), line.curve));
    for (unsigned type = 0; type < 4; ++type)
      row.add(type <= maxMixCurveType() ? STR_VCURVETYPE[type] : "");
    const int sensor = inputTelemetrySensor(line);
    row.signedNumber(sensor >= 0 ? inputTelemetryScaleMax(line) : -1);
    row.number(line.scale);
    row.number(sensor >= 0 ? g_model.telemetrySensors[sensor].prec : 0);
    row.number(CURVE_REF_EXPO);
  }
  for (int trim = -int(keysGetMaxTrims()); trim <= TRIM_OFF; ++trim) {
    if (!inputTrimAvailable(line, trim)) continue;
    row.signedNumber(trim);
    row.add(getTrimSourceLabel(abs(line.srcRaw), trim));
  }
}

void fillMixSpec(Row& row, uint8_t index, bool detailed)
{
  const auto& line = *mixAddress(index);
  row.number(rowRevision(line, index) & MixRevisionMask);
  row.signedNumber(MIX_WEIGHT_MIN);
  row.number(MIX_WEIGHT_MAX);
  row.signedNumber(MIX_OFFSET_MIN);
  row.number(MIX_OFFSET_MAX);
  row.signedNumber(mixHasMultiplex(index, line) ? int(line.mltpx) : -1);
  row.number(mixFlightModeMask());
  row.number(line.flightModes & mixFlightModeMask());
  row.number(!line.carryTrim);
  row.number(line.mixWarn);
  row.number(line.delayPrec);
  row.number(line.delayUp);
  row.number(line.delayDown);
  row.number(line.speedPrec);
  row.number(line.speedUp);
  row.number(line.speedDown);
  row.number(DELAY_MAX);
  row.number(choiceId(line.srcRaw));
  row.number(choiceId(line.swtch));
  row.number(line.curve.type);
  row.number(maxMixCurveType());
  row.signedNumber(sourceNumber(line.curve.value).value);
  row.number(sourceNumber(line.curve.value).isSource);
  row.signedNumber(line.curve.type == CURVE_REF_CUSTOM ? -MAX_CURVES :
                   line.curve.type == CURVE_REF_FUNC ? 0 : -100);
  row.number(line.curve.type == CURVE_REF_CUSTOM ? MAX_CURVES :
             line.curve.type == CURVE_REF_FUNC ? CURVE_BASE - 1 : 100);
  char text[48];
  row.add(getValueOrSrcVarString(text, sizeof(text), line.weight, 0, "%"));
  row.add(getValueOrSrcVarString(text, sizeof(text), line.offset, 0, "%"));
  row.number((sourceNumber(line.weight).isSource ? 0 : 1) | (sourceNumber(line.offset).isSource ? 0 : 2));
  for (unsigned opt = 0; opt < 3; ++opt) row.add(STR_VMLTPX[opt]);
  row.add(getSourceString(line.srcRaw));
  row.add(!line.swtch ? "" : getSwitchPositionName(text, line.swtch));
  row.add(getCurveRefString(text, sizeof(text), line.curve));
  for (unsigned opt = 0; opt < 4; ++opt) row.add(opt <= maxMixCurveType() ? STR_VCURVETYPE[opt] : "");
  row.number(3);
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  for (const auto field : {uint16_t(line.weight), uint16_t(line.offset), uint16_t(line.curve.value)}) {
    const auto value = sourceNumber(field);
    row.number(value.isSource ? choiceId(value.value) : 0);
  }
  if (detailed) {
    row.add(line.name, sizeof(line.name));
    row.number(sizeof(line.name));
  }
}

void fillMixChoice(Row& row, bool switches, uint16_t value)
{
  row.number(value);
  if (switches) {
    row.add(getSwitchPositionName(choiceValue(value)));
  } else {
    row.add(getSourceString(choiceValue(value)));
  }
}

void fillSensorSpec(Row& row, unsigned index)
{
  const auto& sensor = g_model.telemetrySensors[index];
  sensorFocusRevision = rowRevision(sensor, index) & 0xffffffu;
  row.number(index);
  row.number(sensorFocusRevision);
  row.number(sensorFlags(sensor));
  row.add(sensor.label, TELEM_LABEL_LEN);
  row.number(sensor.type);
  row.number(sensor.formula);
  row.number(sensor.unit);
  row.number(sensor.prec);
  row.number(sensor.id);
  row.number(sensor.instance);
  row.number(sensor.custom.ratio);
  row.signedNumber(sensor.custom.offset);
  row.number(sensor.unit == UNIT_RPMS);
  row.number(MIXSRC_MAX_VALUE);
  row.number(sensor.logs | (sensor.autoOffset << 1) | (sensor.filter << 2) |
             (sensor.onlyPositive << 3) | (sensor.persistent << 4));
  for (unsigned i = 0; i < 4; ++i) row.signedNumber(sensorSource(sensor, i));
  row.number(sensor.cell.index);
  row.add(sensor.unit <= UNIT_MAX ? STR_VTELEMUNIT[sensor.unit] : "");
  row.add(sensor.type == TELEM_TYPE_CALCULATED && sensor.formula <= TELEM_FORMULA_LAST
              ? STR_VFORMULAS[sensor.formula] : "");
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  for (unsigned i = 0; i < 4; ++i) row.number(sensorSourceKind(sensor, i));
  const auto fields = sensorFlags(sensor);
  for (unsigned i = 0; i < 4; ++i) {
    if (!(fields & (1u << (SensorSource1 + i)))) {
      row.add("");
      continue;
    }
    const int source = sensorSource(sensor, i);
    const int id = abs(source);
    if (!id) row.add("");
    else if (id <= MAX_TELEMETRY_SENSORS) row.add(g_model.telemetrySensors[id - 1].label, TELEM_LABEL_LEN);
    else row.add("");
  }
  row.add(sensor.cell.index <= TELEM_CELL_INDEX_LAST ? STR_VCELLINDEX[sensor.cell.index] : "");
}

unsigned sensorChoiceEnd(SensorChoices kind)
{
  switch (kind) {
    case Formulas: return TELEM_FORMULA_LAST + 1;
    case Units: return UNIT_MAX + 1;
    case CellIndex: return TELEM_CELL_INDEX_LAST + 1;
    case Arithmetic: return MAX_TELEMETRY_SENSORS + 1;
    default: return MAX_TELEMETRY_SENSORS + 1;
  }
}

bool sensorChoiceAvailable(SensorChoices kind, unsigned value)
{
  return kind == Formulas || kind == Units || kind == CellIndex ||
         (sensorFocus >= 0 && validSensorSource(sensorFocus, kind, value));
}

void fillSensorChoice(Row& row, SensorChoices kind, unsigned value)
{
  row.number(value);
  if (kind == Formulas) row.add(STR_VFORMULAS[value]);
  else if (kind == Units) row.add(STR_VTELEMUNIT[value]);
  else if (kind == CellIndex) row.add(STR_VCELLINDEX[value]);
  else if (!value) row.add("");
  else row.add(g_model.telemetrySensors[value - 1].label, TELEM_LABEL_LEN);
}

void prepareSensorLive(tmr10ms_t now)
{
  if (sensorLiveFirst >= sensorLiveEnd || tmr10ms_t(now - sensorLiveSent) < 6) return;
  if (memcmp(sensorModelFile, g_eeGeneral.currModelFilename, sizeof(sensorModelFile))) {
    sensorLiveEnd = 0;
    return;
  }
  for (unsigned step = sensorLiveFirst; step < sensorLiveEnd; ++step) {
    const unsigned i = sensorLiveNext;
    sensorLiveNext = i + 1 < sensorLiveEnd ? i + 1 : sensorLiveFirst;
    auto& item = telemetryItems[i];
    const auto& sensor = g_model.telemetrySensors[i];
    if (!sensor.isAvailable()) continue;
    const auto ref = MIXSRC_FIRST_TELEM + 3 * i;
    const uint8_t status = !item.isAvailable() ? 0 : item.isOld() ? 2 : 1;
    uint8_t packet[20] = {1, 12, uint8_t(i), status,
                          uint8_t(item.hasReceiveTime() ? item.getDelaySinceLastValue() : 255)};
    if (status) {
      const char* value = getSourceCustomValueString(ref, getValue(ref), LEFT);
      Row text;
      text.add(value, sizeof(packet) - 6);
      memcpy(packet + 5, text.bytes, text.length);
    }
    if (bluetoothRioFreshFormat() && packet[5] <= 10) {
      packet[1] = 16;
      const uint32_t stamp = time_get_ms();
      for (unsigned b = 0; b < 4; ++b) packet[16 + b] = stamp >> (8 * b);
    }
    if (bluetoothQueueRioLive(packet)) sensorLiveSent = now;
    else sensorLiveNext = i;  // Re-sample when the queue can accept data.
    break;
  }
}

void fillOutputSpec(Row& row, uint8_t index)
{
  const auto& output = *limitAddress(index);
  row.number(outputRevision(output, index));
  row.signedNumber(outputLimit(output.min).value - LIMIT_STD_MAX);
  row.signedNumber(outputLimit(output.max).value + LIMIT_STD_MAX);
  row.signedNumber(outputLimit(output.offset).value);
  row.number(output.revert);
  row.number(outputEndpointLimit(g_model.extendedLimits));
  row.number(LIMIT_STD_MAX);
  row.number((outputLimit(output.min).isSource ? 0 : 1) | (outputLimit(output.max).isSource ? 0 : 2) |
             (outputLimit(output.offset).isSource ? 0 : 4));
  char text[48];
  row.add(getLimitNumString(text, sizeof(text), output.min, PREC1, -LIMIT_STD_MAX, true));
  row.add(getLimitNumString(text, sizeof(text), output.max, PREC1, LIMIT_STD_MAX, true));
  row.add(getLimitNumString(text, sizeof(text), output.offset, PREC1, 0, true));
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.number(output.symetrical);
}

void prepareChannelPreview(tmr10ms_t now)
{
  if (previewSlot < 0 || tmr10ms_t(now - previewSent) < 10) return;
  if (memcmp(previewFile, g_eeGeneral.currModelFilename, sizeof(previewFile))) {
    previewSlot = -1;
    return;
  }
  unsigned channel = previewSlot;
  if (previewPage == Mixes) {
    if (channel >= MAX_MIXERS) return;
    auto& line = *mixAddress(channel);
    if (!mixLineExists(line)) return;
    channel = line.destCh;
  }
  if (channel >= MAX_OUTPUT_CHANNELS) return;
  const int16_t raw = channelOutputs[channel];
  const int16_t output = calcRESXto1000(raw);
  const int16_t mixed = calcRESXto1000(ex_chans[channel]);
  const uint16_t pulse = PPM_CH_CENTER(channel) + raw / 2;
  const uint8_t packet[20] = {1, 11, uint8_t(previewSlot), uint8_t(channel),
                             uint8_t(output), uint8_t(uint16_t(output) >> 8),
                             uint8_t(mixed), uint8_t(uint16_t(mixed) >> 8),
                             uint8_t(pulse), uint8_t(pulse >> 8), previewPage};
  if (bluetoothQueueRioBrowse(packet)) previewSent = now;
}

void putCurvePercent(char* destination, int value)
{
  constexpr char digits[] = "0123456789abcdef";
  const int encoded = limit<int>(-100, value, 100) + 100;
  destination[0] = digits[encoded >> 4];
  destination[1] = digits[encoded & 0xf];
}

void fillCurveSpec(Row& row, unsigned index)
{
  const auto& curve = g_model.curves[index];
  const auto* points = curveAddress(index);
  const int count = curveCount(index);
  row.number(index);
  row.number(curveRevision(index));
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.add(curve.name, sizeof(curve.name));
  row.number(curve.type);
  row.number(curve.smooth);
  row.number(count);
  row.number(MAX_POINTS_PER_CURVE);
  row.add(STR_CURVE_TYPES[CURVE_TYPE_STANDARD], 13);
  row.add(STR_CURVE_TYPES[CURVE_TYPE_CUSTOM], 13);

  char coordinates[MAX_POINTS_PER_CURVE * 4];
  for (int i = 0; i < count; ++i) {
    const int x = curve.type == CURVE_TYPE_CUSTOM && i > 0 && i < count - 1
        ? points[count + i - 1] : -100 + 200 * i / (count - 1);
    putCurvePercent(coordinates + i * 4, x);
    putCurvePercent(coordinates + i * 4 + 2, points[i]);
  }
  row.add(coordinates, count * 4);
  char preview[CurveSamples * 2];
  for (unsigned i = 0; i < CurveSamples; ++i) {
    const int x = -RESX + int(i * 2 * RESX / (CurveSamples - 1));
    putCurvePercent(preview + i * 2, calcRESXto100(applyCustomCurve(x, index)));
  }
  row.add(preview, sizeof(preview));
}

void fillLogicalSpec(Row& row, unsigned index)
{
  const auto& line = *lswAddress(index);
  row.number(index);
  row.number(logicalRevision(line, index));
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.number(line.func);
  row.add(line.func <= LS_FUNC_MAX ? STR_VCSWFUNC[line.func] : "");
  for (unsigned f = LogicalV1; f <= LogicalPersistent; ++f) {
    const auto field = LogicalField(f);
    LogicalDescriptor descriptor{};
    if (!logicalFieldDescriptor(line, field, descriptor)) continue;
    row.number(f);
    row.number(descriptor.kind);
    row.signedNumber(descriptor.value);
    row.signedNumber(descriptor.minimum);
    row.signedNumber(descriptor.maximum);
    row.number(descriptor.decimals);
    if (descriptor.kind == LogicalSource) row.add(getSourceString(descriptor.value));
    else if (descriptor.kind == LogicalSwitch) row.add(getSwitchPositionName(descriptor.value));
    else if (descriptor.kind == LogicalNumber) {
      const int value = abs(line.v1) <= MIXSRC_LAST_CH ? calc100toRESX(descriptor.value) : descriptor.value;
      row.add(getSourceCustomValueString(line.v1, value, 0));
    } else row.add("");
  }
}

unsigned logicalChoiceEnd(LogicalChoices kind)
{
  switch (kind) {
    case LogicalFunctions: return LS_FUNC_COUNT;
    case LogicalSources: return INPUTSRC_LAST + 1;
    default: return SWSRC_LAST_IN_LOGICAL_SWITCHES + 1;
  }
}

int logicalChoiceValue(LogicalChoices kind, unsigned index)
{
  return kind == LogicalSwitchesNegative ? -int(index) : int(index);
}

bool logicalChoiceAvailable(LogicalChoices kind, unsigned index)
{
  if (kind == LogicalFunctions) return true;
  if (kind == LogicalSources) return isSourceAvailable(index);
  return (kind != LogicalSwitchesNegative || index != 0) &&
         logicalSwitchAvailable(logicalChoiceValue(kind, index));
}

void fillLogicalChoice(Row& row, LogicalChoices kind, unsigned index)
{
  const int value = logicalChoiceValue(kind, index);
  row.signedNumber(value);
  if (kind == LogicalFunctions) row.add(STR_VCSWFUNC[index]);
  else if (kind == LogicalSources) row.add(getSourceString(value));
  else row.add(getSwitchPositionName(value));
}

void prepareRuleLive(tmr10ms_t now)
{
  static RioTrainerSnapshot trainerFrame;
  static uint8_t trainerChunk, trainerSequence;
  static uint32_t trainerFrameModel;
  if (ruleLivePage == TrainerPage && activeModelId() == ruleLiveModel) {
    if (trainerChunk && (trainerFrameModel != ruleLiveModel ||
                         trainerFrame.mode != g_model.trainerData.mode ||
                         now - trainerFrame.at >= 100)) {
      trainerChunk = 0;
      ++trainerSequence;
    }
    if (!trainerChunk) {
      if (now - ruleLiveSent < 10) return;
      trainerFrameModel = ruleLiveModel;
      if (!getRioTrainerSnapshot(trainerFrame)) {
        trainerFrame.count = 0;
        trainerFrame.first = 0;
        trainerFrame.origin = RioTrainerSignal;
        trainerFrame.mode = g_model.trainerData.mode;
      }
    }
    // Carry the model ID, sample sequence, channel offset and input source.
    // All fragments describe one completed trainer sample.
    uint8_t packet[20] = {1, 21};
    for (unsigned i = 0; i < 4; ++i) packet[2 + i] = ruleLiveModel >> (8 * i);
    packet[6] = trainerSequence;
    packet[7] = (trainerFrame.first << 4) | trainerChunk;
    packet[8] = trainerFrame.count;
    packet[9] = (trainerFrame.mode << 4) | trainerFrame.origin;
    const unsigned first = trainerChunk * 5;
    for (unsigned i = 0; i < 5 && first + i < trainerFrame.count; ++i) {
      const auto value = uint16_t(trainerFrame.channels[first + i]);
      packet[10 + i * 2] = value;
      packet[11 + i * 2] = value >> 8;
    }
    if (bluetoothQueueRioLive(packet)) {
      if (first + 5 >= trainerFrame.count) {
        trainerChunk = 0;
        ++trainerSequence;
        ruleLiveSent = now;
      } else {
        ++trainerChunk;
      }
    }
    return;
  }
  if (trainerChunk) {
    trainerChunk = 0;
    ++trainerSequence;
  }
  if (!ruleLivePage || activeModelId() != ruleLiveModel || tmr10ms_t(now - ruleLiveSent) < 20) return;
#if defined(LUA_MODEL_SCRIPTS)
  if (ruleLivePage == ModelScripts) {
    static_assert(MAX_SCRIPT_OUTPUTS <= 6);
    if (scriptFocus < 0 || scriptFocus >= MAX_SCRIPTS || !modelCustomScriptsEnabled()) return;
    uint8_t packet[20] = {1, 22};
    for (unsigned b = 0; b < 4; ++b) packet[2 + b] = ruleLiveModel >> (8 * b);
    packet[6] = scriptFocus;
    if (luaState == INTERPRETER_RUNNING && g_model.scriptsData[scriptFocus].file[0]) {
      const auto& io = scriptInputsOutputs[scriptFocus];
      packet[7] = std::min<unsigned>(io.outputsCount, MAX_SCRIPT_OUTPUTS);
      for (unsigned i = 0; i < packet[7]; ++i) {
        const uint16_t value = calcRESXto1000(io.outputs[i].value);
        packet[8 + i * 2] = value;
        packet[9 + i * 2] = value >> 8;
      }
    }
    if (bluetoothQueueRioLive(packet)) ruleLiveSent = now;
    return;
  }
#endif
  if (ruleLivePage == RfModules) {
    uint8_t packet[20] = {1, 20};
    for (unsigned i = 0; i < 4; ++i) packet[2 + i] = ruleLiveModel >> (8 * i);
    if (!mixerTaskTryLock()) return;
    for (unsigned slot = 0; slot < 2; ++slot) {
      if (!hasRfBay(slot)) continue;
      const auto bay = rfModule(slot);
      auto* status = packet + 6 + 7 * slot;
      const auto& md = g_model.moduleData[bay];
      const auto driver = pulsesGetModuleDriver(bay);
      const auto period = md.type ? mixerSchedulerGetPeriod(bay) : 0;
      status[0] = md.type;
      status[1] = getModuleMode(bay);
      status[2] = (driver->drv && driver->ctx ? 1 : 0) |
                  (isModuleCrossfire(bay) || isModuleUsingSport(bay, md.type) ? 2 : 0) |
                  (isModuleCrossfire(bay) && isModuleELRS(bay) ? 4 : 0);
      status[3] = period;
      status[4] = period >> 8;
      if (md.type) status[5] = getRioRfLink(bay, status[6]);
    }
    mixerTaskUnlock();
    if (bluetoothQueueRioLive(packet)) ruleLiveSent = now;
    return;
  }
  if (ruleLivePage == TimerPage) {
    uint8_t packet[20] = {1, 19};
    for (unsigned i = 0; i < 4; ++i) packet[2 + i] = ruleLiveModel >> (8 * i);
    if (!mixerTaskTryLock()) return;
    for (unsigned timer = 0; timer < TIMERS; ++timer) {
      const uint32_t value = timerDisplayValue(timer);
      for (unsigned b = 0; b < 4; ++b) packet[6 + timer * 4 + b] = value >> (8 * b);
    }
    mixerTaskUnlock();
    packet[18] = TIMERS;
    if (bluetoothQueueRioLive(packet)) ruleLiveSent = now;
    return;
  }
  const bool special = ruleLivePage == SpecialFunctions;
  if (special ? !modelSFEnabled() : !modelLSEnabled()) return;
  uint8_t packet[20] = {1, uint8_t(special ? 18 : 17)};
  for (unsigned i = 0; i < 4; ++i) packet[2 + i] = ruleLiveModel >> (8 * i);
  if (!mixerTaskTryLock()) return;
  for (unsigned i = 0; i < (special ? MAX_SPECIAL_FUNCTIONS : MAX_LOGICAL_SWITCHES); ++i) {
    const bool active = special ? modelFunctionsContext.isFunctionSwitchActive(i)
                                : getSwitch(SWSRC_FIRST_LOGICAL_SWITCH + i);
    if (active) packet[6 + i / 8] |= 1u << (i % 8);
  }
  mixerTaskUnlock();
  if (bluetoothQueueRioLive(packet)) ruleLiveSent = now;
}

const char* specialOptionLabel(const CustomFunctionData& line, SpecialField field, int value, char (&text)[32])
{
  if (field == SpecialTrigger) return value ? getSwitchPositionName(value) : "---";
  if (field == SpecialAction) return value >= 0 && value < FUNC_MAX ? funcGetLabel(value) : "---";
  if (field == SpecialEnabled) return STR_OFFON[value != 0];
  if (field == SpecialRepeat) {
    if (specialScriptFunction(line.func)) return value == 0 ? "On" : "1x";
    if (value < 0) return "!1x";
    if (!value) return "1x";
    snprintf(text, sizeof(text), "%d s", value * CFN_PLAY_REPEAT_MUL);
    return text;
  }
  if (field == SpecialMode) {
    switch (value) {
      case FUNC_ADJUST_GVAR_CONSTANT: return STR_CONSTANT;
      case FUNC_ADJUST_GVAR_SOURCE: return STR_MIXSOURCE;
      case FUNC_ADJUST_GVAR_SOURCERAW: return STR_MIXSOURCERAW;
      case FUNC_ADJUST_GVAR_GVAR: return STR_GLOBALVAR;
      case FUNC_ADJUST_GVAR_INCDEC: return STR_INCDEC;
      default: return "---";
    }
  }
  if (field == SpecialIndex) {
    if (line.func == FUNC_SET_TIMER) {
      snprintf(text, sizeof(text), "%s %d", STR_TIMER, value + 1);
      return text;
    }
    if (line.func == FUNC_ADJUST_GVAR) return getSourceString(value + MIXSRC_FIRST_GVAR);
#if defined(FUNCTION_SWITCHES)
    if (line.func == FUNC_PUSH_CUST_SWITCH) return switchGetDefaultName(value);
#endif
  }
  switch (line.func) {
    case FUNC_TRAINER:
      if (!value) return STR_STICKS;
      if (value == adcGetMaxInputs(ADC_INPUT_MAIN) + 1) return STR_CHANS;
      return value > 0 && value <= adcGetMaxInputs(ADC_INPUT_MAIN) ? getMainControlLabel(value - 1) : "---";
    case FUNC_RESET:
      if (value < 0) return "---";
      if (value < FUNC_RESET_PARAM_FIRST_TELEM) return STR_VFSWRESET[value];
      if (value < FUNC_RESET_PARAM_FIRST_TELEM + MAX_TELEMETRY_SENSORS) {
        snprintf(text, sizeof(text), "%.*s", TELEM_LABEL_LEN,
                 g_model.telemetrySensors[value - FUNC_RESET_PARAM_FIRST_TELEM].label);
        return text;
      }
      return "---";
    case FUNC_SET_FAILSAFE: return value == 0 ? "Internal" : "External";
    case FUNC_PLAY_SOUND:
      return value >= 0 && value < AU_SPECIAL_SOUND_LAST - AU_SPECIAL_SOUND_FIRST ? STR_FUNCSOUNDS[value] : "---";
    case FUNC_ADJUST_GVAR:
      if (line.all.mode == FUNC_ADJUST_GVAR_GVAR) return getSourceString(value + MIXSRC_FIRST_GVAR);
      break;
  }
  return "";
}

void fillSpecialSpec(Row& row, unsigned index)
{
  const auto& line = g_model.customFn[index];
  row.number(index);
  row.number(specialRevision(line, index));
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.number(line.swtch ? unsigned(line.func) + 1 : 0);
  row.add(line.swtch && line.func < FUNC_MAX ? funcGetLabel(line.func) : "");
  for (unsigned f = SpecialTrigger; f <= SpecialEnabled; ++f) {
    if (f == SpecialAction) continue;  // The action is in the header.
    const auto field = SpecialField(f);
    SpecialDescriptor descriptor{};
    if (!specialFieldDescriptor(line, field, descriptor)) continue;
    row.number(f);
    row.number(descriptor.kind);
    row.signedNumber(descriptor.value);
    row.signedNumber(descriptor.minimum);
    row.signedNumber(descriptor.maximum);
    row.number(descriptor.decimals);
    if (descriptor.kind == SpecialFile) row.add(line.play.name, LEN_FUNCTION_NAME);
    else if (descriptor.kind == SpecialSource) row.add(getSourceString(descriptor.value));
    else if (descriptor.kind == SpecialNumber || descriptor.kind == SpecialSeconds) row.add("");
    else {
      char text[32];
      row.add(specialOptionLabel(line, field, descriptor.value, text));
    }
    row.add(descriptor.label);
  }
}

SpecialField specialChoiceField(SpecialChoices kind)
{
  switch (kind) {
    case SpecialActions: return SpecialAction;
    case SpecialSwitches:
    case SpecialInvertedSwitches: return SpecialTrigger;
    case SpecialIndices: return SpecialIndex;
    case SpecialModes: return SpecialMode;
    case SpecialRepeats: return SpecialRepeat;
    default: return SpecialValue;
  }
}

unsigned specialChoiceEnd(SpecialChoices kind)
{
  if (specialFocus < 0 || !modelSFEnabled()) return 0;
  if (kind == SpecialActions) return FUNC_MAX;
  if (kind == SpecialSwitches || kind == SpecialInvertedSwitches) return SWSRC_LAST + 1;
  if (kind == SpecialSources) {
    SpecialDescriptor d{};
    return specialFieldDescriptor(g_model.customFn[specialFocus], SpecialValue, d) && d.kind == SpecialSource
           ? unsigned(d.maximum) + 1 : 0;
  }
  SpecialDescriptor d{};
  if (!specialFieldDescriptor(g_model.customFn[specialFocus], specialChoiceField(kind), d)) return 0;
  // One offset keeps the audio repeat value -1 representable in a list cursor.
  return d.maximum + (kind == SpecialRepeats ? 2 : 1);
}

int specialChoiceValue(SpecialChoices kind, unsigned index)
{
  if (kind == SpecialActions) return cfn_sorted[index];
  if (kind == SpecialRepeats) return int(index) - 1;
  if (kind == SpecialInvertedSwitches) return -int(index);
  return index;
}

bool validSpecialFocus()
{
  return specialFocus >= 0 && specialFocus < MAX_SPECIAL_FUNCTIONS && modelSFEnabled() &&
         specialFocusRevision == specialRevision(g_model.customFn[specialFocus], specialFocus);
}

bool specialChoiceAvailable(SpecialChoices kind, unsigned index)
{
  if (!validSpecialFocus() || (kind == SpecialInvertedSwitches && index == 0)) return false;
  return specialOptionAvailable(g_model.customFn[specialFocus], specialChoiceField(kind),
                                specialChoiceValue(kind, index));
}

void fillSpecialChoice(Row& row, SpecialChoices kind, unsigned index)
{
  const auto value = specialChoiceValue(kind, index);
  row.signedNumber(value);
  char text[32];
  if (kind == SpecialSources) row.add(getSourceString(value));
  else row.add(specialOptionLabel(g_model.customFn[specialFocus], specialChoiceField(kind), value, text));
}

void fillFlightModeSpec(Row& row, unsigned slot)
{
  const auto& mode = *flightModeAddress(slot);
  row.number(slot);
  row.number(rowRevision(mode, slot) & FlightRevisionMask);
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.add(mode.name, LEN_FLIGHT_MODE_NAME);
  row.number(LEN_FLIGHT_MODE_NAME);
  row.signedNumber(mode.swtch);
  row.add(slot && mode.swtch ? getSwitchPositionName(mode.swtch) : "");
  row.number(mode.fadeIn);
  row.number(mode.fadeOut);
  row.number(DELAY_MAX);
  row.number(flightTrimLimit());
  row.number(TRIM_MODE_NONE);
  row.number(TRIM_MODE_3POS);
  for (unsigned i = 0; i < keysGetMaxTrims(); ++i) {
    const auto& trim = mode.trim[i];
    row.number(i);
    row.add(getSourceString(MIXSRC_FIRST_TRIM + i), 12);
    row.number(trim.mode);
    row.signedNumber(trim.value);
    row.signedNumber(getTrimValue(slot, i));
    row.number(isFlightTrimValueEditable(slot, trim.mode));
  }
}

void fillFlightTrimChoices(Row& row, unsigned slot, unsigned trim)
{
  uint32_t available = 0;
  for (unsigned mode = 0; mode < 32; ++mode)
    if (isFlightTrimModeAvailable(slot, trim, mode)) available |= uint32_t(1) << mode;
  row.number(available);
  row.number(TRIM_MODE_NONE);
  row.number(TRIM_MODE_3POS);
}

#if defined(GVARS)
void fillGVarSpec(Row& row, unsigned slot)
{
  GVarData config{};
  struct ModeValue {
    int parent;
    int effective;
    unsigned choices;
  } values[MAX_FLIGHT_MODES];
  unsigned count;
  uint32_t revision;
  {
    MixerExclusion lock;
    config = g_model.gvars[slot];
    revision = gvarRevision(slot);
    count = gvarModeCount();
    for (unsigned fm = 0; fm < count; ++fm) {
      unsigned choices = 0;
      for (unsigned parent = 0; parent < count; ++parent)
        if (isGVarReferenceAvailable(slot, fm, parent)) choices |= 1u << parent;
      values[fm] = {gvarReferenceMode(slot, fm), getGVarValue(slot, fm), choices};
    }
  }
  row.number(slot);
  row.number(revision);
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.add(config.name, LEN_GVAR_NAME);
  row.number(LEN_GVAR_NAME);
  row.number(config.unit);
  row.number(config.prec);
  row.number(config.popup);
  row.signedNumber(GVAR_MIN + config.min);
  row.signedNumber(GVAR_MAX - config.max);
  row.signedNumber(GVAR_MIN);
  row.signedNumber(GVAR_MAX);
  for (unsigned fm = 0; fm < count; ++fm) {
    row.signedNumber(values[fm].parent);
    row.signedNumber(values[fm].effective);
    row.number(values[fm].choices);
  }
}
#endif

void fillTimerSpec(Row& row, unsigned slot)
{
  const auto timer = g_model.timers[slot];
  row.number(slot);
  row.number(timerRevision(slot));
  row.add(g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME);
  row.add(timer.name, LEN_TIMER_NAME);
  row.number(LEN_TIMER_NAME);
  row.number(timer.mode);
  row.signedNumber(timer.swtch);
  row.add(timer.swtch ? getSwitchPositionName(timer.swtch) : "");
  row.number(timer.start);
  row.number(TIMER_START_MAX);
  row.number(timer.showElapsed);
  row.number(timer.minuteBeep);
  row.number(timer.countdownBeep + (timer.extraHaptic ? COUNTDOWN_NON_HAPTIC_LAST + 1 : 0));
  row.number(COUNTDOWN_COUNT);
  row.number(timer.countdownStart + 2);
  row.number(timer.persistent);
  for (unsigned mode = 0; mode < TMRMODE_COUNT; ++mode) row.add(STR_TIMER_MODES[mode]);
}

void fillRow(Row& row, uint8_t page, uint16_t index)
{
  char text[64];
  switch (page) {
#if defined(GVARS)
    case GlobalVariables: {
      const auto& config = g_model.gvars[index];
      row.number(index);
      row.add(config.name, LEN_GVAR_NAME);
      const auto fm = getFlightMode();
      row.signedNumber(getGVarValue(index, fm));
      row.number(config.prec);
      row.number(config.unit);
      row.number(fm);
      break;
    }
#endif
    case TrainerPage:
      fillTrainerRow(row, index);
      break;
    case RfModules:
      fillRfRow(row, index);
      break;
#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
    case ModelMetadata:
      fillMetadataRow(row, index);
      break;
#endif
#if defined(USBJ_EX)
    case UsbJoystickPage:
      fillJoystickRow(row, index);
      break;
#endif
#if defined(HELI)
    case HeliPage:
      fillHeliRow(row, index);
      break;
#endif
#if defined(FUNCTION_SWITCHES)
    case FunctionSwitchPage:
      fillFunctionSwitchRow(row, index);
      break;
#endif
#if defined(GUI) && defined(COLORLCD)
    case ModelNotes:
      fillModelNotesRow(row, index);
      break;
#endif
    case ModelSetupPage:
      fillSetupRow(row, index);
      break;
    case TimerPage: {
      const auto& timer = g_model.timers[index];
      row.number(index);
      row.add(timer.name, LEN_TIMER_NAME);
      row.add(STR_TIMER_MODES[timer.mode <= TMRMODE_MAX ? timer.mode : unsigned(TMRMODE_OFF)]);
      row.add(timer.swtch ? getSwitchPositionName(timer.swtch) : "");
      break;
    }
    case FlightModePage: {
      const auto& mode = *flightModeAddress(index);
      row.number(index);
      row.add(mode.name, LEN_FLIGHT_MODE_NAME);
      row.add(index && mode.swtch ? getSwitchPositionName(mode.swtch) : "");
      break;
    }
    case SpecialFunctions: {
      const auto& line = g_model.customFn[index];
      row.number(index);
      row.add(line.swtch && line.func < FUNC_MAX ? funcGetLabel(line.func) : "");
      row.add(line.swtch ? getSwitchPositionName(line.swtch) : "");
      row.number(line.active);
      break;
    }
    case LogicalSwitches: {
      const auto& line = *lswAddress(index);
      row.number(index);
      row.add(line.func <= LS_FUNC_MAX ? STR_VCSWFUNC[line.func] : "");
      break;
    }
    case Curves: {
      const auto& curve = g_model.curves[index];
      row.number(index);
      row.add(curve.name, sizeof(curve.name));
      row.add(STR_CURVE_TYPES[curve.type]);
      row.number(curveCount(index));
      row.number(curve.smooth);
      break;
    }
    case Catalog: {
      const auto* model = modelCellManager[index];
      row.add(model->modelName, LEN_MODEL_NAME);
      row.add(model->modelFilename, LEN_MODEL_FILENAME);
      row.number(model == modelCellManager.getCurrentModel());
      break;
    }
    case Inputs: {
      const auto& line = *expoAddress(index);
      row.number(line.chn + 1);
      fillInputOrMix(row, MIXSRC_FIRST_INPUT + line.chn, line.srcRaw,
                     line.name, line.weight, line.offset, line.swtch, line.curve, line.flightModes);
      row.number(line.mode);
      addEditFields(row, line, index, UINT32_MAX);
      break;
    }
    case Mixes: {
      const auto& line = *mixAddress(index);
      row.number(line.destCh + 1);
      fillInputOrMix(row, MIXSRC_FIRST_CH + line.destCh, line.srcRaw,
                     line.name, line.weight, line.offset, line.swtch, line.curve, line.flightModes);
      row.add(STR_VMLTPX[line.mltpx < 3 ? line.mltpx : 0]);
      addEditFields(row, line, index, MixRevisionMask);
      row.number(2);  // Detailed mix editor with source-backed fields.
      break;
    }
    case Outputs: {
      const auto& output = *limitAddress(index);
      row.number(index + 1);
      row.add(output.name, LEN_CHANNEL_NAME);
      row.add(getLimitNumString(text, sizeof(text), output.min, PREC1, -LIMITS_MIN_MAX_OFFSET, true));
      row.add(getLimitNumString(text, sizeof(text), output.max, PREC1, LIMITS_MIN_MAX_OFFSET, true));
      row.add(getLimitNumString(text, sizeof(text), output.offset, PREC1, 0, true));
      row.number(PPM_CENTER + output.ppmCenter);
      row.number(output.symetrical);
      row.number(output.revert);
      row.add(output.curve ? getCurveString(text, output.curve) : "");
      row.number(outputRevision(output, index));
      break;
    }
    case Telemetry: {
      const auto& sensor = g_model.telemetrySensors[index];
      auto& item = telemetryItems[index];
      const auto source = MIXSRC_FIRST_TELEM + 3 * index;
      row.number(index + 1);
      row.add(sensor.label, TELEM_LABEL_LEN);
      row.add(item.isAvailable() ? getSourceCustomValueString(source, getValue(source), LEFT) : "");
      row.number(item.isAvailable() ? (item.isOld() ? 2 : 1) : 0);
      row.add(sensor.unit <= UNIT_MAX ? STR_VTELEMUNIT[sensor.unit] : "");
      row.number(sensor.prec);
      row.number(sensor.type);
      row.number(sensor.logs);
      if (!sensor.type) {
        snprintf(text, sizeof(text), "%04X", unsigned(sensor.id));
        row.add(text);
      } else {
        row.add("");
      }
      row.number(rowRevision(sensor, index) & 0xffffffu);
      break;
    }
  }
}

}

namespace {

constexpr uint16_t MovedChoiceLeaseRequest = 0x4d56;
enum class MovedChoiceScope : uint8_t {
  None, InputSource, MixSource, LinkedSource, InputSwitch, MixSwitch,
  LogicalSource, LogicalSwitch, SpecialSource, SpecialSwitch, ModelSwitch,
  ThrottleTrace, ThrottleTrim, HeliSource, ScriptSource, RfArmingSwitch
};

// Keep an independent baseline. Native source pickers and switch warnings
// continue to own getMovedSource() and getMovedSwitch().
struct RioMovedChoice {
  MovedChoiceScope scope = MovedChoiceScope::None;
  uint32_t model;
  uint16_t cursor;
  tmr10ms_t activity, sampled;
  uint8_t token;
  bool inverted, primed, pending;
  int16_t analogs[MAX_ANALOG_INPUTS];
  int16_t trims[MAX_TRIMS];
  swarnstate_t switches;
  uint8_t positions[MAX_POTS];
  uint8_t packet[20];
} movedChoice{};

bool movedChoiceIsSource(MovedChoiceScope scope)
{
  return scope == MovedChoiceScope::InputSource || scope == MovedChoiceScope::MixSource ||
         scope == MovedChoiceScope::LinkedSource || scope == MovedChoiceScope::LogicalSource ||
         scope == MovedChoiceScope::SpecialSource || scope == MovedChoiceScope::ThrottleTrace ||
         scope == MovedChoiceScope::ThrottleTrim || scope == MovedChoiceScope::HeliSource ||
         scope == MovedChoiceScope::ScriptSource;
}

bool availableMovedChoice(const RioMovedChoice& state, int id)
{
  switch (state.scope) {
    case MovedChoiceScope::InputSource: return inputChoiceAvailable(id, false);
    case MovedChoiceScope::MixSource: return mixChoiceAvailable(id, false);
    case MovedChoiceScope::LinkedSource: return editorSourceAvailable(id, MIXSRC_FIRST);
    case MovedChoiceScope::InputSwitch: return inputChoiceAvailable(id, true);
    case MovedChoiceScope::MixSwitch: return mixChoiceAvailable(id, true);
    case MovedChoiceScope::LogicalSource: return logicalChoiceAvailable(LogicalSources, id);
    case MovedChoiceScope::LogicalSwitch:
      return logicalChoiceAvailable(state.inverted ? LogicalSwitchesNegative : LogicalSwitchesPositive, id);
    case MovedChoiceScope::SpecialSource: return specialChoiceAvailable(SpecialSources, id);
    case MovedChoiceScope::SpecialSwitch:
      return specialChoiceAvailable(state.inverted ? SpecialInvertedSwitches : SpecialSwitches, id);
    case MovedChoiceScope::ModelSwitch: return browseSwitchAvailable(state.inverted ? -id : id);
    case MovedChoiceScope::ThrottleTrace: return setupSourceAvailable(ThrottleTrace, id);
    case MovedChoiceScope::ThrottleTrim: return setupSourceAvailable(ThrottleTrimSource, id);
#if defined(HELI)
    case MovedChoiceScope::HeliSource: return heliSourceAvailable(id);
#endif
#if defined(LUA_MODEL_SCRIPTS)
    case MovedChoiceScope::ScriptSource: return scriptSourceAvailable(id);
#endif
    case MovedChoiceScope::RfArmingSwitch: return rfArmingSwitchAvailable(id);
    default: return false;
  }
}

void setMovedChoice(tmr10ms_t now)
{
  auto scope = MovedChoiceScope::None;
  bool inverted = false;
  unsigned listStart = 0;
  if ((browse.page == Inputs || browse.page == Mixes) &&
      (browse.mixQuery & CurveChoiceOffset) == MixChoiceOffset) {
    if (browse.mixQuery & SwitchChoices)
      scope = browse.page == Inputs ? MovedChoiceScope::InputSwitch : MovedChoiceScope::MixSwitch;
    else if (!(browse.page == Inputs || (browse.mixQuery & LinkedSourceChoices)) ||
             !(browse.mixQuery & TelemetrySourceChoices)) {
      scope = browse.page == Inputs ? MovedChoiceScope::InputSource :
          browse.mixQuery & LinkedSourceChoices ? MovedChoiceScope::LinkedSource : MovedChoiceScope::MixSource;
    }
  } else if (browse.switchQuery) {
    scope = MovedChoiceScope::ModelSwitch;
    inverted = browse.switchQuery & BrowseSwitchInverted;
  } else if (browse.logicalQuery) {
    const auto kind = LogicalChoices((browse.logicalQuery >> 10) & 3);
    if (kind == LogicalSources) scope = MovedChoiceScope::LogicalSource;
    else if (kind != LogicalFunctions) {
      scope = MovedChoiceScope::LogicalSwitch;
      inverted = kind == LogicalSwitchesNegative;
    }
  } else if (browse.specialQuery && (browse.specialQuery & SpecialFileQuery) != SpecialFileQuery) {
    const auto kind = SpecialChoices((browse.specialQuery >> 9) & 7);
    if (kind == SpecialSources) scope = MovedChoiceScope::SpecialSource;
    else if (kind == SpecialSwitches || kind == SpecialInvertedSwitches) {
      scope = MovedChoiceScope::SpecialSwitch;
      inverted = kind == SpecialInvertedSwitches;
    }
  } else if (browse.page == ModelSetupPage && browse.first >= SetupTraceChoices && browse.first < SetupOther) {
    const bool trim = browse.first >= SetupTrimChoices;
    scope = trim ? MovedChoiceScope::ThrottleTrim : MovedChoiceScope::ThrottleTrace;
    listStart = trim ? SetupTrimChoices : SetupTraceChoices;
#if defined(HELI)
  } else if (browse.page == HeliPage && browse.first >= HeliSourceStart) {
    scope = MovedChoiceScope::HeliSource;
    listStart = HeliSourceStart;
#endif
#if defined(LUA_MODEL_SCRIPTS)
  } else if (browse.page == ModelScripts && browse.first >= ScriptSourceCursor) {
    scope = MovedChoiceScope::ScriptSource;
    listStart = ScriptSourceCursor;
#endif
  } else if (browse.page == RfModules && browse.first >= RfArmingSwitches) {
    scope = MovedChoiceScope::RfArmingSwitch;
    listStart = RfArmingSwitches;
  }
  auto& state = movedChoice;
  const auto model = scope == MovedChoiceScope::None ? 0 : activeModelId();
  // Setup editors fetch successive pages while the same picker remains open.
  // Keep its baseline and repeat the latest suggestion with the new token.
  const bool continuation = listStart && browse.first > listStart && browse.first > state.cursor &&
                            state.scope == scope && state.model == model;
  state.scope = scope;
  state.inverted = inverted;
  state.token = browse.token;
  state.model = model;
  state.cursor = browse.first;
  state.activity = now;
  if (continuation) {
    state.packet[2] = state.token;
    state.pending = state.packet[3] != 0;
  } else {
    state.sampled = now;
    state.primed = state.pending = false;
    state.packet[3] = 0;
  }
}

void prepareMovedChoice(tmr10ms_t now)
{
  auto& state = movedChoice;
  if (state.scope == MovedChoiceScope::None) return;
  if (tmr10ms_t(now - state.activity) > 600 || state.model != activeModelId()) {
    state.scope = MovedChoiceScope::None;
    return;
  }
  if (tmr10ms_t(now - state.sampled) < 5) return;
  state.sampled = now;
  const bool source = movedChoiceIsSource(state.scope);
  int detected = 0;
  // ADC is calibrated in EdgeTX units. Accumulate slow knob moves and ignore
  // stick jitter until they cross the same threshold as the onboard picker.
  int distance = (2 * RESX) / XPOTS_MULTIPOS_COUNT;
  if (source) {
    const unsigned flex = adcGetInputOffset(ADC_INPUT_FLEX);
    for (unsigned i = 0; i < MAX_ANALOG_INPUTS; ++i) {
      const int value = calibratedAnalogs[i];
      const int delta = abs(value - state.analogs[i]);
      if (!state.primed) state.analogs[i] = value;
      else if (delta > distance) {
        const int id = i >= flex ? MIXSRC_FIRST_POT + i - flex
                                 : MIXSRC_FIRST_STICK + inputMappingConvertMode(i);
        if (availableMovedChoice(state, id)) {
          detected = id;
          distance = delta;
        }
      }
    }
    if (detected) memcpy(state.analogs, calibratedAnalogs, sizeof(state.analogs));
    for (unsigned i = 0; i < keysGetMaxTrims(); ++i) {
      const auto value = getTrimValue(mixerCurrentFlightMode, i);
      if (!detected && state.primed && value != state.trims[i] &&
          availableMovedChoice(state, MIXSRC_FIRST_TRIM + i)) detected = MIXSRC_FIRST_TRIM + i;
      state.trims[i] = value;
    }
  }

  swarnstate_t current = 0;
  for (unsigned i = 0; i < switchGetMaxAllSwitches(); ++i) {
    if (!SWITCH_EXISTS(i)) continue;
#if defined(FUNCTION_SWITCHES)
    const unsigned next = switchIsCustomSwitch(i) ? (g_model.cfsState(i) ? 3 : 1)
                        : (RESX + getValue(MIXSRC_FIRST_SWITCH + i)) / RESX + 1;
#else
    const unsigned next = (RESX + getValue(MIXSRC_FIRST_SWITCH + i)) / RESX + 1;
#endif
    current |= swarnstate_t(next) << (i * 2);
    if (!state.primed || next == ((state.switches >> (i * 2)) & 3)) continue;
    const int id = source ? MIXSRC_FIRST_SWITCH + i : i * 3 + next;
    if (availableMovedChoice(state, id)) detected = id;
  }
  state.switches = current;
  if (!source) {
    for (unsigned i = 0; i < MAX_POTS; ++i) {
      if (!IS_POT_MULTIPOS(i)) continue;
      const auto next = getXPotPosition(i);
      if (state.primed && next != state.positions[i]) {
        const int id = SWSRC_FIRST_MULTIPOS_SWITCH + i * XPOTS_MULTIPOS_COUNT + next;
        if (availableMovedChoice(state, id)) detected = id;
      }
      state.positions[i] = next;
    }
  }
  state.primed = true;
  if (detected) {
    const int value = state.inverted ? -detected : detected;
    const char* label = source ? getSourceString(value) : getSwitchPositionName(value);
    memset(state.packet, 0, sizeof(state.packet));
    state.packet[0] = 1;
    state.packet[1] = 28;
    state.packet[2] = state.token;
    state.packet[4] = uint8_t(value);
    state.packet[5] = uint16_t(value) >> 8;
    Row name;
    name.add(label, sizeof(state.packet) - 6);
    state.packet[3] = name.bytes[0];
    memcpy(state.packet + 6, name.bytes + 1, name.bytes[0]);
    state.pending = name.bytes[0] != 0;
  }
  if (state.pending && bluetoothQueueRioLive(state.packet)) state.pending = false;
}

}  // namespace

void bluetoothPrepareRioBrowse()
{
  uint32_t request;
  const auto now = get_tmr10ms();
  static uint8_t result[20];
  static bool resultPending;
  static tmr10ms_t resultAt;
  if (resultPending && (bluetoothQueueRioBrowse(result) ||
                       tmr10ms_t(now - resultAt) > 300)) resultPending = false;
  uint8_t edit[7];
  rioModelFilesTick(now);
  if (!resultPending && bluetoothTakeRioInputEdit(edit)) {
    memset(result, 0, sizeof(result));
    result[0] = 1;
    result[1] = 10;
    result[2] = edit[0] == 0xff && (edit[1] & 0xe0) == 0x80
        ? rioModelFilesCommand(edit, result + 10, now, modelMayBeLive()) : applyAndSaveEdit(edit);
    memcpy(result + 3, edit, sizeof(edit));
    resultAt = now;
    resultPending = !bluetoothQueueRioBrowse(result);
  }
  if (resultPending) return;

  static bool clockPending;
  static uint8_t clockToken;
  static uint32_t clockReceived;
  if (!clockPending) clockPending = bluetoothTakeRioClock(clockToken, clockReceived);
  if (clockPending) {
    const uint32_t sent = time_get_ms();
    uint8_t clock[20] = {1, 14, clockToken};
    for (unsigned b = 0; b < 4; ++b) {
      clock[3 + b] = clockReceived >> (8 * b);
      clock[7 + b] = sent >> (8 * b);
    }
    if (bluetoothQueueRioBrowse(clock)) clockPending = false;
  }
  const bool haveRequest = bluetoothTakeRioBrowseRequest(request);
  if (haveRequest && (request >> 8) == (uint32_t(MovedChoiceLeaseRequest) << 8)) {
    if (movedChoice.scope != MovedChoiceScope::None && uint8_t(request) == movedChoice.token)
      movedChoice.activity = now;
  } else if (haveRequest) {
    browse = {};
    browse.token = request;
    browse.page = request >> 8;
    browse.next = request >> 16;
#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
    if (browse.page == Telemetry && (browse.next & 0xfc00) == MetadataRoute) {
      browse.page = ModelMetadata;
      browse.next &= MetadataLimit - 1;
      if (browse.next >= MetadataImages) {
        loadModelImages(browse.next - MetadataImages);
        browse.next = MetadataImages;
      }
    } else
#endif
#if defined(USBJ_EX)
    if (browse.page == Telemetry && (browse.next & JoystickRouteMask) == JoystickRoute) {
      browse.page = UsbJoystickPage;
      browse.next &= ~JoystickRouteMask;
    } else
#endif
#if defined(HELI)
    if (browse.page == Telemetry && (browse.next & HeliRouteMask) == HeliRoute) {
      browse.page = HeliPage;
      browse.next &= ~HeliRouteMask;
    } else
#endif
#if defined(FUNCTION_SWITCHES)
    if (browse.page == Telemetry && (browse.next & FunctionSwitchRouteMask) == FunctionSwitchRoute) {
      browse.page = FunctionSwitchPage;
      browse.next &= ~FunctionSwitchRouteMask;
    } else
#endif
#if defined(GUI) && defined(COLORLCD)
    if (browse.page == Telemetry && (browse.next & ModelNotesMask) == ModelNotesRoute) {
      browse.page = ModelNotes;
      browse.next &= ~ModelNotesMask;
      if (!loadModelNotes(browse.next)) browse.status = 2;
    } else
#endif
#if defined(LUA_MODEL_SCRIPTS)
    if (browse.page == Telemetry && (browse.next & 0xff00) == ScriptRoute) {
      browse.page = ModelScripts;
      browse.next &= 0xff;
      if (browse.next >= ScriptDetails) scriptFocus = (browse.next - ScriptDetails) / ScriptStride;
    } else if (browse.page == Telemetry && (browse.next & 0xf800) == ScriptSourceRoute) {
      browse.page = ModelScripts;
      browse.next &= 0x07ff;
      if (browse.next < ScriptSourceCursor && browse.next >= ScriptFiles)
        loadScriptFiles(browse.next - ScriptFiles);
    } else
#endif
    if (browse.page == Telemetry && (browse.next & SpecialBrowseRoute) == SpecialBrowseRoute) {
      browse.page = SpecialFunctions;
      browse.next &= ~SpecialBrowseRoute;
    } else if (browse.page == Telemetry && (browse.next & 0xff00) == TrainerBrowseRoute) {
      browse.page = TrainerPage;
      browse.next &= 0xff;
    } else if (browse.page == Telemetry && (browse.next & SetupRouteMask) == RfBrowseRoute) {
      browse.page = RfModules;
      browse.next &= ~RfBrowseRoute;
    } else if (browse.page == Telemetry && (browse.next & SetupRouteMask) == SetupBrowseRoute) {
      browse.page = ModelSetupPage;
      browse.next &= ~SetupBrowseRoute;
    } else if (browse.page == Telemetry && (browse.next & TimerBrowseRoute) == TimerBrowseRoute) {
      browse.page = TimerPage;
      browse.next &= ~TimerBrowseRoute;
#if defined(GVARS)
    } else if (browse.page == Telemetry && (browse.next & GVarBrowseRoute) == GVarBrowseRoute) {
      browse.page = GlobalVariables;
      browse.next &= ~GVarBrowseRoute;
#endif
    } else if (browse.page == Telemetry && (browse.next & CurveBrowseRoute)) {
      browse.page = Curves;
      browse.next &= ~CurveBrowseRoute;
    } else if (browse.page == Telemetry && (browse.next & LogicalBrowseRoute)) {
      browse.page = LogicalSwitches;
      browse.next &= ~LogicalBrowseRoute;
    } else if (browse.page == Telemetry && (browse.next & FlightBrowseRoute)) {
      browse.page = FlightModePage;
      browse.next &= ~FlightBrowseRoute;
    }
    ruleLivePage = browse.page == LogicalSwitches || browse.page == SpecialFunctions ||
                   browse.page == TimerPage || browse.page == RfModules ||
                   browse.page == TrainerPage
#if defined(LUA_MODEL_SCRIPTS)
                   || (browse.page == ModelScripts && browse.next >= ScriptDetails && browse.next < ScriptFiles)
#endif
                   ? browse.page : 0;
    setRioTrainerMonitor(ruleLivePage == TrainerPage);
    if (ruleLivePage) ruleLiveModel = activeModelId();
    if (browse.page != SpecialFunctions) specialFocus = -1;
    browse.started = now;
    memcpy(browse.activeFile, g_eeGeneral.currModelFilename, sizeof(browse.activeFile));
    browse.first = browse.next;
    if (browse.page == Telemetry) {
      previewSlot = -1;
      if (memcmp(sensorModelFile, browse.activeFile, sizeof(sensorModelFile))) sensorLiveEnd = 0;
      memcpy(sensorModelFile, browse.activeFile, sizeof(sensorModelFile));
      if (browse.next & MixSpecOffset) {
        const int slot = browse.next == SensorAddQuery ? availableTelemetryIndex() : browse.next & 0xff;
        sensorLiveEnd = 0;
        if (slot >= 0 && slot < MAX_TELEMETRY_SENSORS) {
          sensorFocus = slot;
          fillSensorSpec(browse.row, slot);
          sensorLiveFirst = sensorLiveNext = slot;
          sensorLiveEnd = slot + 1;
        }
        browse.next = pageSize(Telemetry);
      } else if (browse.next & SensorChoiceQuery) {
        browse.sensorQuery = browse.next;
        browse.next &= 0xff;
      } else {
        sensorFocus = -1;
      }
    } else {
      sensorFocus = -1;
      sensorLiveEnd = 0;
    }
#if defined(GVARS)
    if (browse.page == GlobalVariables && (browse.next & MixSpecOffset)) {
      previewSlot = -1;
      const unsigned slot = browse.next & ~MixSpecOffset;
      if (slot < pageSize(GlobalVariables)) fillGVarSpec(browse.row, slot);
      else browse.status = 1;
      browse.next = pageSize(GlobalVariables);
    } else
#endif
    if (browse.page == TimerPage && (browse.next & MixSpecOffset)) {
      previewSlot = -1;
      const unsigned slot = browse.next & ~MixSpecOffset;
      if (slot < TIMERS) fillTimerSpec(browse.row, slot);
      else browse.status = 1;
      browse.next = pageSize(TimerPage);
    } else if (browse.page == FlightModePage && (browse.next & FlightTrimQuery) == FlightTrimQuery) {
      previewSlot = -1;
      const unsigned slot = browse.next & 0xf, trim = (browse.next >> 4) & 7;
      if (slot < pageSize(FlightModePage) && trim < keysGetMaxTrims()) fillFlightTrimChoices(browse.row, slot, trim);
      else browse.status = 1;
      browse.next = pageSize(FlightModePage);
    } else if (browse.page == FlightModePage && (browse.next & MixSpecOffset)) {
      previewSlot = -1;
      const unsigned slot = browse.next & ~MixSpecOffset;
      if (slot < pageSize(FlightModePage)) fillFlightModeSpec(browse.row, slot);
      else browse.status = 1;
      browse.next = pageSize(FlightModePage);
    } else if ((browse.page == FlightModePage || browse.page == TimerPage) && (browse.next & MixChoiceOffset)) {
      previewSlot = -1;
      browse.switchQuery = browse.next;
      browse.next &= 0x03ff;
    } else if (browse.page == SpecialFunctions && (browse.next & SpecialFileQuery) == SpecialFileQuery) {
      previewSlot = -1;
      browse.specialQuery = browse.next;
      browse.next = 0;
      specialFiles.count = 0;
      specialFiles.more = false;
      if (validSpecialFocus() && specialFileFunction(g_model.customFn[specialFocus].func))
        loadSpecialFiles(g_model.customFn[specialFocus].func, browse.specialQuery & 0x0fff);
    } else if (browse.page == SpecialFunctions && (browse.next & MixSpecOffset)) {
      previewSlot = -1;
      const unsigned slot = browse.next & ~MixSpecOffset;
      if (slot < pageSize(SpecialFunctions)) {
        specialFocus = slot;
        specialFocusRevision = specialRevision(g_model.customFn[slot], slot);
        specialFiles.count = 0;
        fillSpecialSpec(browse.row, slot);
      } else {
        specialFocus = -1;
        browse.status = 1;
      }
      browse.next = pageSize(SpecialFunctions);
    } else if (browse.page == SpecialFunctions && (browse.next & SpecialChoiceQuery)) {
      previewSlot = -1;
      browse.specialQuery = browse.next;
      browse.next &= SpecialChoiceIndex;
    } else if (browse.page == LogicalSwitches && (browse.next & MixSpecOffset)) {
      const unsigned slot = browse.next & ~MixSpecOffset;
      previewSlot = -1;
      if (slot < pageSize(LogicalSwitches)) fillLogicalSpec(browse.row, slot);
      else browse.status = 1;
      browse.next = pageSize(LogicalSwitches);
    } else if (browse.page == LogicalSwitches && (browse.next & LogicalChoiceQuery)) {
      previewSlot = -1;
      browse.logicalQuery = browse.next;
      browse.next &= LogicalChoiceIndex;
    } else if (browse.page == Curves && (browse.next & MixSpecOffset)) {
      const unsigned index = browse.next & ~MixSpecOffset;
      previewSlot = -1;
      if (index < pageSize(Curves) && validCurve(index)) fillCurveSpec(browse.row, index);
      else browse.status = 1;
      browse.next = pageSize(Curves);
    } else if (browse.page == Outputs && (browse.next & MixSpecOffset)) {
      const unsigned channel = browse.next & ~MixSpecOffset;
      if (channel < MAX_OUTPUT_CHANNELS) {
        previewSlot = channel;
        previewPage = Outputs;
        memcpy(previewFile, browse.activeFile, sizeof(previewFile));
        fillOutputSpec(browse.row, channel);
      } else {
        browse.status = 1;
      }
      browse.next = pageSize(Outputs);
    } else if ((browse.page == Inputs || browse.page == Mixes) &&
               (browse.next & (MixSpecOffset | MixChoiceOffset))) {
      browse.mixQuery = browse.next;
      if ((browse.mixQuery & CurveChoiceOffset) == MixSpecOffset) {
        const unsigned slot = browse.mixQuery & MixSlotMask;
        if (browse.page == Inputs) {
          previewSlot = -1;
          if (slot < pageSize(Inputs) && rowAvailable(Inputs, slot)) fillInputSpec(browse.row, slot, browse.mixQuery & DetailedEditorSpec);
          else browse.status = 1;
        } else if (slot < pageSize(Mixes) && rowAvailable(Mixes, slot)) {
          previewSlot = slot;
          previewPage = Mixes;
          memcpy(previewFile, browse.activeFile, sizeof(previewFile));
          fillMixSpec(browse.row, slot, browse.mixQuery & DetailedEditorSpec);
        } else {
          browse.status = 1;
        }
        browse.next = pageSize(browse.page);
      } else {
        browse.next &= ChoiceIndexMask;
        if (browse.page == Inputs || (browse.mixQuery & LinkedSourceChoices)) {
          browse.next &= ~(TelemetrySourceChoices | LinkedSourceChoices);
          if (browse.mixQuery & TelemetrySourceChoices)
            browse.next = std::max<unsigned>(browse.next, MIXSRC_FIRST_TELEM);
        }
      }
    } else {
      previewSlot = -1;
    }
    setMovedChoice(now);
  }
  prepareMovedChoice(now);
  prepareSensorLive(now);
  if (!browse.page) {
    prepareRuleLive(now);
    prepareChannelPreview(now);
    return;
  }
  if (tmr10ms_t(now - browse.started) > 2000) {
    browse.page = 0;
    return;
  }
  if (memcmp(browse.activeFile, g_eeGeneral.currModelFilename, sizeof(browse.activeFile))) {
    browse.row.length = 0;
    browse.status = 1;
    previewSlot = -1;
    sensorLiveEnd = 0;
    sensorFocus = -1;
  }

  const bool curveChoices = (browse.mixQuery & CurveChoiceOffset) == CurveChoiceOffset;
  const bool choices = browse.mixQuery & MixChoiceOffset;
  const bool switches = browse.mixQuery & SwitchChoices;
  const bool sensorChoices = browse.sensorQuery != 0;
  const bool inputChoices = browse.page == Inputs;
  const bool linkedSource = choices && !switches && (browse.mixQuery & LinkedSourceChoices);
  const auto sensorKind = SensorChoices((browse.sensorQuery >> 8) & 7);
  const bool logicalChoices = browse.logicalQuery != 0;
  const auto logicalKind = LogicalChoices((browse.logicalQuery >> 10) & 3);
  const bool specialChoices = browse.specialQuery != 0;
  const bool specialFileChoices = (browse.specialQuery & SpecialFileQuery) == SpecialFileQuery;
  const auto specialKind = SpecialChoices((browse.specialQuery >> 9) & 7);
  const bool switchChoices = browse.switchQuery != 0;
  const auto switchChoice = [&](unsigned index) { return (browse.switchQuery & BrowseSwitchInverted) ? -int(index) : int(index); };
  const unsigned end =
#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
                       browse.page == ModelMetadata ? metadataEnd(browse.first) :
#endif
#if defined(USBJ_EX)
                       browse.page == UsbJoystickPage ? joystickPageEnd(browse.first) :
#endif
#if defined(HELI)
                       browse.page == HeliPage ? heliPageEnd(browse.first) :
#endif
#if defined(FUNCTION_SWITCHES)
                       browse.page == FunctionSwitchPage ? fsPageEnd(browse.first) :
#endif
#if defined(GUI) && defined(COLORLCD)
                       browse.page == ModelNotes ? notesBatch.end :
#endif
#if defined(LUA_MODEL_SCRIPTS)
                       browse.page == ModelScripts ? scriptPageEnd(browse.first) :
#endif
                       browse.page == ModelSetupPage ? setupPageEnd(browse.first) :
                       browse.page == RfModules ? rfPageEnd(browse.first) :
                       browse.page == TrainerPage ? trainerPageEnd(browse.first) :
                       switchChoices ? unsigned(SWSRC_LAST_IN_MIXES) + 1 :
                       specialFileChoices ? specialFiles.count :
                       specialChoices ? specialChoiceEnd(specialKind) : logicalChoices ? logicalChoiceEnd(logicalKind) : sensorChoices ? sensorChoiceEnd(sensorKind) : curveChoices ? (switches ? 2 * MAX_CURVES + 1 : CURVE_BASE) : choices ? (switches ? unsigned(SWSRC_LAST_IN_MIXES)
                                        : (inputChoices || linkedSource) ? unsigned(INPUTSRC_LAST) : unsigned(MIXSRC_LAST)) + 1
                                        : pageSize(browse.page);
  if (!browse.row.length && !browse.status) {
    while (!curveChoices && browse.next < end && !(switchChoices ? (!(browse.switchQuery & BrowseSwitchInverted) || browse.next != 0) &&
                                                            browseSwitchAvailable(switchChoice(browse.next)) :
                                           specialFileChoices ? true :
                                           specialChoices ? specialChoiceAvailable(specialKind, browse.next) :
                                           logicalChoices ? logicalChoiceAvailable(logicalKind, browse.next) :
                                           sensorChoices ? sensorChoiceAvailable(sensorKind, browse.next) :
                                           choices ? (linkedSource ? editorSourceAvailable(browse.next, MIXSRC_FIRST) :
                                                      inputChoices ? inputChoiceAvailable(browse.next, switches) :
                                                      ((!switches && browse.next == 0) ||
                                                       mixChoiceAvailable(browse.next, switches))) :
                                           rowAvailable(browse.page, browse.next))) ++browse.next;
    if (browse.count < RowsPerRead && browse.next < end) {
      if (switchChoices) {
        const auto value = switchChoice(browse.next++);
        browse.row.signedNumber(value);
        browse.row.add(value ? getSwitchPositionName(value) : "---");
      } else if (specialFileChoices) {
        browse.row.number((specialFiles.generation << 4) | browse.next);
        browse.row.add(specialFiles.names[browse.next++], LEN_FUNCTION_NAME);
      } else if (specialChoices) fillSpecialChoice(browse.row, specialKind, browse.next++);
      else if (logicalChoices) fillLogicalChoice(browse.row, logicalKind, browse.next++);
      else if (sensorChoices) fillSensorChoice(browse.row, sensorKind, browse.next++);
      else if (curveChoices) {
        const int value = switches ? int(browse.next) - MAX_CURVES : browse.next;
        browse.row.signedNumber(value);
        browse.row.add(switches ? getCurveString(value) : STR_VCURVEFUNC[value]);
        ++browse.next;
      } else if (choices) fillMixChoice(browse.row, switches, browse.next++);
#if defined(LUA_MODEL_SCRIPTS)
      else if (browse.page == ModelScripts) fillModelScriptRow(browse.row, browse.next++, browse.first);
#endif
      else fillRow(browse.row, browse.page, browse.next++);
      browse.position = 0;
    }
  }
  if (!browse.row.length || browse.status) {
    const bool imageChoices =
#if defined(STORAGE_MODELSLIST) && LEN_BITMAP_NAME > 0
        browse.page == ModelMetadata && browse.first >= MetadataImages;
    const auto imageNext = MetadataImages + modelImages.next;
    const auto imageMore = modelImages.more;
#else
        false;
    const unsigned imageNext = 0;
    const bool imageMore = false;
#endif
    const uint16_t next = imageChoices ? imageNext : specialFileChoices ? SpecialFileQuery | specialFiles.next :
                           browse.next | (switchChoices ? browse.switchQuery & ~0x03ff :
                                         specialChoices ? browse.specialQuery & ~SpecialChoiceIndex :
                                         logicalChoices ? browse.logicalQuery & ~LogicalChoiceIndex :
                                         sensorChoices ? browse.sensorQuery & 0xff00 :
                                         choices ? browse.mixQuery & (~ChoiceIndexMask |
                                             ((inputChoices || linkedSource) ? TelemetrySourceChoices | LinkedSourceChoices : 0)) : 0);
    bool more = imageChoices ? imageMore : specialFileChoices ? specialFiles.more : browse.next < end;
#if defined(LUA_MODEL_SCRIPTS)
    if (browse.page == ModelScripts && browse.first >= ScriptFiles && browse.first < ScriptSourceCursor)
      more = scriptFiles.more;
#endif
#if defined(GUI) && defined(COLORLCD)
    if (browse.page == ModelNotes) more = notesBatch.more && next <= 0x7ff;
#endif
    const uint8_t packet[20] = {1, 9, browse.token, browse.page, browse.count,
                                uint8_t(!browse.status && more),
                                uint8_t(next), uint8_t(next >> 8), browse.status};
    if (bluetoothQueueRioBrowse(packet)) {
      if (!browse.status && browse.page == Telemetry && browse.first < SensorChoiceQuery) {
        sensorLiveFirst = sensorLiveNext = browse.first;
        sensorLiveEnd = browse.next;
      }
      browse.page = 0;
    }
    return;
  }
  const auto left = browse.row.length - browse.position;
  const auto length = std::min<unsigned>(left, FragmentBytes);
  const bool last = length == unsigned(left);
  uint8_t packet[20] = {1, 8, browse.token, browse.page, browse.count,
                        uint8_t((browse.position / FragmentBytes) | (last ? 0x80 : 0)), uint8_t(length)};
  memcpy(packet + 7, browse.row.bytes + browse.position, length);
  if (bluetoothQueueRioBrowse(packet)) {
    browse.position += length;
    if (last) {
      browse.row.length = 0;
      ++browse.count;
    }
  }
}
#endif
