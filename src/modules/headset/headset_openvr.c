#include "headset/headset_layer.h"
#include "headset/openvr_runtime.h"
#include "headset/openvr_recenter.h"
#ifdef LOVR_ENABLE_OPENVR_DIAGNOSTIC
#include "headset/openvr_diagnostic.h"
#endif
#include "headset/openvr_assets.h"
#include "headset/openvr_input.h"
#include "headset/openvr_events.h"
#include "headset/openvr_haptics.h"
#include "event/event.h"
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include "headset/openvr_overlay.h"
#include "headset/openvr_vulkan.h"
#include "headset/openvr_frame.h"
#include "headset/openvr_projection.h"
#include "headset/openvr_foveation.h"
#include "graphics/graphics.h"
#include "graphics/graphics_session.h"
#include "graphics/graphics_external.h"
#include "core/gpu.h"
#include "core/os.h"
#include "data/image.h"
#include "core/maf.h"
#include "util.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const HeadsetOps lovrHeadsetOpenVROps;

// SteamVR samples the image it was handed while the next frame renders, so each eye rotates through
// enough images that a copy never writes the one on display. The newest image is still shown at once.
#define SCENE_OUTPUTS 3

struct Layer {
  LayerHeader ownership;
  Layer* next;
  OpenVRPanel panel;
  OpenVRPanelConfig properties;
  Texture* texture;
  Texture* output;
  Pass* pass;
  Device origin;
  float position[3];
  float orientation[4];
  int32_t viewport[4];
  bool orphan;
  bool frozen;
  bool viewportDirty;
  bool submitted;
};

static struct {
  HeadsetConfig config;
  OpenVRRuntime runtime;
  char* model;
  OpenVRFrame frame;
  OpenVRInput input;
  OpenVREvents events;
  OpenVRHaptics haptics;
  uint64_t inputSerial;
  bool inputReady;
  struct {
    bool enabled;
    double next;
    unsigned frames, noHead, noViews, invalidFrames, inputErrors;
    bool down[2];
    unsigned presses[2];
    float stickPeak[2];
  } inputTrace;
  struct {
    OpenVRProjection projection;
    Texture* texture;
    Texture* output[SCENE_OUTPUTS][2];
    uint32_t outputSlot;
    Pass* pass;
    Texture* foveation;
    Image* foveationMap;
    Texture* overlay[2];
    Pass* overlayPass[2];
    Image* overlayImage;
    bool overlaid;
    OpenVRFrameSnapshot render;
    bool captured;
    bool prepared;
    bool requested;
  } scene;
  Layer* all;
  Layer* layers[MAX_LAYERS];
  uint32_t count;
  uint32_t generation;
  uint64_t serial;
  PFN_vkEnumeratePhysicalDevices enumeratePhysicalDevices;
  bool initialized;
  bool stopping;
  bool main;
  float clipNear;
  float clipFar;
  FoveationLevel foveationLevel;
  bool foveationDynamic;
  FoveationMode foveationMode;
  bool foveationOverlay;
} state;

#ifdef LOVR_ENABLE_OPENVR_DIAGNOSTIC
static struct {
  struct VR_IVROverlay_FnTable original;
  struct VR_IVROverlay_FnTable delegated;
  VROverlayHandle_t handles[MAX_LAYERS];
  uint32_t liveOverlayHandles;
  const char* trackingError;
  uint64_t retiredOverlayHandles;
  uint64_t setOverlayTextureCalls;
  uint64_t setOverlayTextureSuccesses;
  EVROverlayError lastSetOverlayTextureError;
} diagnostic;

bool lovrOpenVRDiagnosticObserve(OpenVRDiagnosticObservation* observation) {
  lovrAssert(observation, "openvr diagnostic: observation is null");
  lovrAssert(!diagnostic.trackingError, "openvr diagnostic: %s", diagnostic.trackingError);
  bool connected = state.runtime.initialized;
  lovrAssert(!connected || (state.runtime.applications && state.runtime.applications->GetCurrentSceneProcessId),
    "openvr diagnostic: connected runtime has no applications scene oracle");
  *observation = (OpenVRDiagnosticObservation) {
    .connected = connected,
    .cleanupPending = state.stopping,
    .generation = state.generation,
    .currentScenePID = connected ? state.runtime.applications->GetCurrentSceneProcessId() : 0,
    .liveOverlayHandles = diagnostic.liveOverlayHandles,
    .retiredOverlayHandles = diagnostic.retiredOverlayHandles,
    .setOverlayTextureCalls = diagnostic.setOverlayTextureCalls,
    .setOverlayTextureSuccesses = diagnostic.setOverlayTextureSuccesses,
    .lastSetOverlayTextureError = diagnostic.lastSetOverlayTextureError
  };
  return true;
}

static EVROverlayError OPENVR_FNTABLE_CALLTYPE diagnosticCreateOverlay(char* key, char* name, VROverlayHandle_t* handle) {
  EVROverlayError error = diagnostic.original.CreateOverlay(key, name, handle);
  if (handle && *handle) {
    uint32_t slot = MAX_LAYERS;
    for (uint32_t i = 0; i < MAX_LAYERS; i++) {
      if (diagnostic.handles[i] == *handle) {
        diagnostic.trackingError = "duplicate created overlay handle";
        return error;
      }
      if (!diagnostic.handles[i] && slot == MAX_LAYERS) slot = i;
    }
    if (slot == MAX_LAYERS) {
      diagnostic.trackingError = "overlay handle tracker exhausted";
    } else {
      diagnostic.handles[slot] = *handle;
      diagnostic.liveOverlayHandles++;
    }
  } else if (error == EVROverlayError_VROverlayError_None) {
    diagnostic.trackingError = "successful overlay creation returned no handle";
  }
  return error;
}

static EVROverlayError OPENVR_FNTABLE_CALLTYPE diagnosticDestroyOverlay(VROverlayHandle_t handle) {
  EVROverlayError error = diagnostic.original.DestroyOverlay(handle);
  uint32_t slot = MAX_LAYERS;
  for (uint32_t i = 0; i < MAX_LAYERS; i++) {
    if (handle && diagnostic.handles[i] == handle) { slot = i; break; }
  }
  if (slot == MAX_LAYERS) {
    diagnostic.trackingError = "destruction of an untracked overlay handle";
  } else if (error == EVROverlayError_VROverlayError_None) {
    diagnostic.handles[slot] = 0;
    diagnostic.liveOverlayHandles--;
    if (diagnostic.retiredOverlayHandles == UINT64_MAX) diagnostic.trackingError = "retired overlay counter overflow";
    else diagnostic.retiredOverlayHandles++;
  }
  return error;
}

static EVROverlayError OPENVR_FNTABLE_CALLTYPE diagnosticSetOverlayTexture(VROverlayHandle_t handle, struct Texture_t* texture) {
  if (diagnostic.setOverlayTextureCalls == UINT64_MAX) diagnostic.trackingError = "overlay texture call counter overflow";
  else diagnostic.setOverlayTextureCalls++;
  EVROverlayError error = diagnostic.original.SetOverlayTexture(handle, texture);
  diagnostic.lastSetOverlayTextureError = error;
  if (error == EVROverlayError_VROverlayError_None) {
    if (diagnostic.setOverlayTextureSuccesses == UINT64_MAX) diagnostic.trackingError = "overlay texture success counter overflow";
    else diagnostic.setOverlayTextureSuccesses++;
  }
  return error;
}

static void diagnosticDelegateOverlay(void) {
  if (state.runtime.overlay == &diagnostic.delegated) return;
  diagnostic.original = *state.runtime.overlay;
  diagnostic.delegated = diagnostic.original;
  diagnostic.delegated.CreateOverlay = diagnosticCreateOverlay;
  diagnostic.delegated.DestroyOverlay = diagnosticDestroyOverlay;
  diagnostic.delegated.SetOverlayTexture = diagnosticSetOverlayTexture;
  state.runtime.overlay = &diagnostic.delegated;
}
#endif

static bool panelResult(OpenVRPanelResult result) {
  if (result.status == OPENVR_PANEL_OK) return true;
  lovrSetError("openvr: %s: overlay error %d (cleanup %d)", result.operation ? result.operation : "panel", result.error, result.cleanupError);
  return false;
}

static bool current(Layer* layer) {
  lovrAssert(layer && layer->ownership.creator == &lovrHeadsetOpenVROps && state.generation &&
    layer->ownership.generation == state.generation && !state.stopping && !layer->orphan,
    "openvr: layer belongs to an inactive headset session");
  return true;
}

static void unlinkLayer(Layer* layer) {
  Layer** link = &state.all;
  while (*link && *link != layer) link = &(*link)->next;
  if (*link) *link = layer->next;
  layer->next = NULL;
}

static bool retireLayer(Layer* layer) {
  if (layer->panel.handle && !panelResult(lovrOpenVRPanelDestroy(&layer->panel))) return false;
  lovrGraphicsInvalidateSessionPass(layer->pass);
  lovrGraphicsInvalidateSessionTexture(layer->texture);
  lovrGraphicsInvalidateSessionTexture(layer->output);
  lovrRelease(layer->pass, lovrPassDestroy);
  lovrRelease(layer->texture, lovrTextureDestroy);
  lovrRelease(layer->output, lovrTextureDestroy);
  layer->pass = NULL;
  layer->texture = NULL;
  layer->output = NULL;
  unlinkLayer(layer);
  if (layer->orphan) lovrFree(layer);
  return true;
}

static void layerDestroy(void* ref) {
  Layer* layer = ref;
  layer->orphan = true;
  if (!layer->panel.handle && !layer->texture && !layer->output && !layer->pass) {
    unlinkLayer(layer);
    lovrFree(layer);
    return;
  }
  if (state.stopping) return;
  if (lovrGraphicsQuiesceSessionResources()) {
    retireLayer(layer);
    lovrGraphicsDrainSessionResources();
  }
}

static bool projectionResult(OpenVRProjectionResult result) {
  if (result.status == OPENVR_PROJECTION_OK) return true;
  lovrSetError("openvr: %s: projection eye %u error %d (cleanup %d)", result.operation ? result.operation : "projection", result.eye, result.error, result.cleanupError);
  return false;
}

static OpenVRProjectionResult invalidateFrame(void) {
  lovrOpenVRInputClear(&state.input);
  lovrOpenVRHapticsClear(&state.haptics);
  state.inputSerial = 0;
  memset(&state.frame.snapshot, 0, sizeof(state.frame.snapshot));
  state.scene.captured = state.scene.prepared = state.scene.requested = false;
  return lovrOpenVRProjectionHide(&state.scene.projection);
}

static bool failInputUpdate(const char* operation, EVRInputError error) {
  OpenVRProjectionResult hidden = invalidateFrame();
  lovrSetError("openvr: %s error %d; scene hide: %s eye %u error %d (cleanup %d)",
    operation, error, hidden.operation ? hidden.operation : "ok", hidden.eye, hidden.error, hidden.cleanupError);
  return false;
}

static bool hasSceneOutputs(void) {
  for (unsigned slot = 0; slot < SCENE_OUTPUTS; slot++) {
    if (state.scene.output[slot][0] || state.scene.output[slot][1]) return true;
  }
  return false;
}

static bool retireScene(void) {
  if ((state.scene.projection.eyes[0] || state.scene.projection.eyes[1]) &&
      !projectionResult(lovrOpenVRProjectionDestroy(&state.scene.projection))) return false;
  lovrGraphicsInvalidateSessionPass(state.scene.pass);
  lovrGraphicsInvalidateSessionTexture(state.scene.texture);
  for (unsigned slot = 0; slot < SCENE_OUTPUTS; slot++) {
    for (unsigned eye = 0; eye < 2; eye++) lovrGraphicsInvalidateSessionTexture(state.scene.output[slot][eye]);
  }
  lovrGraphicsInvalidateSessionTexture(state.scene.foveation);
  for (unsigned eye = 0; eye < 2; eye++) {
    lovrGraphicsInvalidateSessionTexture(state.scene.overlay[eye]);
    lovrGraphicsInvalidateSessionPass(state.scene.overlayPass[eye]);
  }
  lovrRelease(state.scene.pass, lovrPassDestroy);
  lovrRelease(state.scene.texture, lovrTextureDestroy);
  for (unsigned slot = 0; slot < SCENE_OUTPUTS; slot++) {
    for (unsigned eye = 0; eye < 2; eye++) lovrRelease(state.scene.output[slot][eye], lovrTextureDestroy);
  }
  lovrRelease(state.scene.foveation, lovrTextureDestroy);
  for (unsigned eye = 0; eye < 2; eye++) {
    lovrRelease(state.scene.overlay[eye], lovrTextureDestroy);
    lovrRelease(state.scene.overlayPass[eye], lovrPassDestroy);
  }
  lovrRelease(state.scene.overlayImage, lovrImageDestroy);
  lovrRelease(state.scene.foveationMap, lovrImageDestroy);
  memset(&state.scene, 0, sizeof(state.scene));
  return true;
}

static bool cleanup(void) {
  if (!state.stopping) return true;
  if (!lovrGraphicsQuiesceSessionResources()) return false;
  bool ok = retireScene();
  for (Layer* layer = state.all, *next; layer; layer = next) {
    next = layer->next;
    if (!retireLayer(layer)) ok = false;
  }
  if (!lovrGraphicsDrainSessionResources()) ok = false;
  if (ok) state.stopping = false;
  return ok;
}

static void pushEventTransitions(const OpenVREventEffects* effects) {
  if (effects->visibilityChanged) lovrEventPush((Event) { .type = EVENT_VISIBLE, .data.visible.visible = state.events.visible });
  if (effects->inputFocusChanged) lovrEventPush((Event) { .type = EVENT_FOCUS,
    .data.focus.focused = state.events.inputFocus, .data.focus.display = DISPLAY_HEADSET });
  if (effects->activityChanged) lovrEventPush((Event) { .type = EVENT_MOUNT,
    .data.mount.mounted = state.events.activityKnown && state.events.active });
}
static void stop(void) {
  state.generation = 0;
  lovrOpenVRInputClear(&state.input);
  lovrOpenVRHapticsClear(&state.haptics);
  OpenVREventEffects effects;
  lovrOpenVREventsStop(&state.events, &effects);
  pushEventTransitions(&effects);
  state.inputSerial = 0;
  memset(&state.frame, 0, sizeof(state.frame));
  state.stopping = state.all != NULL || state.scene.projection.eyes[0] || state.scene.projection.eyes[1] ||
    state.scene.texture || hasSceneOutputs() || state.scene.pass ||
    state.scene.foveation || state.scene.overlay[0] || state.scene.overlay[1] ||
    state.scene.overlayPass[0] || state.scene.overlayPass[1] || state.stopping;
  if (state.scene.projection.eyes[0] || state.scene.projection.eyes[1])
    projectionResult(lovrOpenVRProjectionHide(&state.scene.projection));
  for (Layer* layer = state.all; layer; layer = layer->next) {
    if (layer->panel.handle) panelResult(lovrOpenVRPanelHide(&layer->panel));
  }
  uint32_t count = state.count;
  state.count = 0;
  state.main = false;
  for (uint32_t i = 0; i < count; i++) {
    Layer* layer = state.layers[i];
    state.layers[i] = NULL;
    lovrRelease(layer, layerDestroy);
  }
  cleanup();
}

static bool disconnect(void) {
  stop();
  if (!cleanup()) return false;
  lovrOpenVRInputReset(&state.input);
  state.inputReady = false;
  lovrOpenVRDisconnect(&state.runtime);
  free(state.model);
  state.model = NULL;
  return true;
}

static bool init(HeadsetConfig* config) {
  lovrAssert(config && !state.initialized, "openvr: backend is already initialized or config is null");
  lovrAssert(isfinite(config->supersample) && config->supersample > 0.f, "openvr: supersample must be finite and positive");
  state.config = *config;
  state.clipNear = .01f;
  state.clipFar = 0.f;
  state.main = true;
  const char* trace = getenv("LOVR_OPENVR_INPUT_TRACE");
  memset(&state.inputTrace, 0, sizeof(state.inputTrace));
  state.inputTrace.enabled = trace && strcmp(trace, "1") == 0;
  lovrOpenVREventsReset(&state.events);
  state.initialized = true;
  return true;
}

static void destroy(void) {
  if (!disconnect()) return;
  memset(&state.config, 0, sizeof(state.config));
  state.enumeratePhysicalDevices = NULL;
  state.initialized = false;
}

static bool connect(void) {
  lovrAssert(state.initialized && state.config.overlay, "openvr: only overlay applications are supported");
  if (state.runtime.initialized && state.inputReady) return true;
  free(state.model);
  state.model = NULL;
  bool shared = false;
#ifdef LOVR_OPENVR_SHARED
  shared = LOVR_OPENVR_SHARED;
#endif
  OpenVRAssetsResult assets = lovrOpenVRAssetsResolve(shared, NULL);
  if (assets.status != OPENVR_ASSETS_OK_PATHS_NOT_PINNED) {
    lovrOpenVRInputReset(&state.input);
    state.inputReady = false;
    lovrOpenVRDisconnect(&state.runtime);
    lovrSetError("openvr: action assets status %d at %s (OS error %d)", assets.status, assets.failingPath, assets.osError);
    return false;
  }
  EVRInitError error = lovrOpenVRConnect(&state.runtime, NULL);
  if (error != EVRInitError_VRInitError_None) {
    lovrOpenVRInputReset(&state.input);
    state.inputReady = false;
    lovrOpenVRDisconnect(&state.runtime);
    lovrSetError("openvr: runtime connection error %d for manifest %s", error, assets.manifest);
    return false;
  }
  EVRInputError inputError = lovrOpenVRInputInit(&state.input, state.runtime.input, assets.manifest);
  if (inputError != EVRInputError_VRInputError_None) {
    lovrOpenVRInputReset(&state.input);
    state.inputReady = false;
    lovrOpenVRDisconnect(&state.runtime);
    lovrSetError("openvr: action manifest %s initialization error %d", assets.manifest, inputError);
    return false;
  }
  state.inputReady = true;
#ifdef LOVR_ENABLE_OPENVR_DIAGNOSTIC
  diagnosticDelegateOverlay();
#endif
  return true;
}

static bool connected(void) { return state.runtime.initialized; }

static bool resolutionInfo(const char** model, uint32_t* width, uint32_t* height) {
  if (model) *model = NULL;
  if (width) *width = 0;
  if (height) *height = 0;
  if (!model || !width || !height || !connected()) return false;

  struct VR_IVRSystem_FnTable* system = state.runtime.system;
  if (!system) return true;
  if (!state.model && system->GetStringTrackedDeviceProperty) {
    ETrackedPropertyError error = ETrackedPropertyError_TrackedProp_Success;
    uint32_t size = system->GetStringTrackedDeviceProperty(k_unTrackedDeviceIndex_Hmd,
      ETrackedDeviceProperty_Prop_ModelNumber_String, NULL, 0, &error);
    if (size > 1 && size <= k_unMaxPropertyStringSize &&
        (error == ETrackedPropertyError_TrackedProp_Success || error == ETrackedPropertyError_TrackedProp_BufferTooSmall)) {
      char* value = malloc(size);
      if (value) {
        memset(value, 0, size);
        error = ETrackedPropertyError_TrackedProp_Success;
        uint32_t written = system->GetStringTrackedDeviceProperty(k_unTrackedDeviceIndex_Hmd,
          ETrackedDeviceProperty_Prop_ModelNumber_String, value, size, &error);
        if (error == ETrackedPropertyError_TrackedProp_Success && written > 1 && written <= size &&
            value[0] && value[written - 1] == '\0') {
          state.model = value;
        } else {
          free(value);
        }
      }
    }
  }
  *model = state.model;
  if (system->GetRecommendedRenderTargetSize) {
    system->GetRecommendedRenderTargetSize(width, height);
    if (!*width || !*height) *width = *height = 0;
  }
  return true;
}

static bool scaleDimensions(uint32_t sourceWidth, uint32_t sourceHeight, float scale, uint32_t* width, uint32_t* height) {
  double w = (double) sourceWidth * scale;
  double h = (double) sourceHeight * scale;
  *width = *height = 0;
  lovrAssert(isfinite(w) && isfinite(h) && w >= 1. && h >= 1. && w <= UINT32_MAX && h <= UINT32_MAX,
    "openvr: scaled scene dimensions are invalid or overflow");
  *width = (uint32_t) w;
  *height = (uint32_t) h;
  return true;
}

static bool setSupersample(float value) {
  if (!isfinite(value) || value <= 0.f) return lovrSetError("openvr: supersample must be finite and positive");
  if (!state.initialized) return lovrSetError("openvr: supersample requires an initialized backend");
  if (state.stopping || state.scene.captured || state.scene.texture || hasSceneOutputs()) {
    return lovrSetError("openvr: supersample must be resolved before scene allocation");
  }
  if (connected() && state.runtime.system && state.runtime.system->GetRecommendedRenderTargetSize) {
    uint32_t width = 0, height = 0;
    state.runtime.system->GetRecommendedRenderTargetSize(&width, &height);
    if (width && height && !scaleDimensions(width, height, value, &width, &height)) return false;
  }
  state.config.supersample = value;
  return true;
}

static bool active(void) { return state.generation != 0 && !state.stopping; }
static uint32_t generation(void) { return state.generation; }
static const char* name(void) { return NULL; }
static const char* driver(void) { return connected() ? "SteamVR" : NULL; }
static bool seated(void) { return state.config.origin == ORIGIN_LOCAL; }
// The standing universe is both the floor and the play area, and SteamVR has no world-locked space.
static HeadsetOrigin headsetOrigin(void) {
  switch (state.config.origin) {
    case ORIGIN_LOCAL:
    case ORIGIN_BOUNDS: return state.config.origin;
    default: return ORIGIN_FLOOR;
  }
}
static HeadsetRecenterStatus getRecenterStatus(void) {
  if (!active()) return HEADSET_RECENTER_UNAVAILABLE;
  return lovrOpenVRGetRecenterStatus(&state.runtime, seated() ?
    ETrackingUniverseOrigin_TrackingUniverseSeated : ETrackingUniverseOrigin_TrackingUniverseStanding);
}
static const char* recenterSpace(void) { return seated() ? "seated" : "standing"; }
static bool recenter(void) {
  if (!active()) {
    lovrSetError("openvr: recenter: headset session is not active");
    return false;
  }
  if (!lovrOpenVRRecenter(&state.runtime, seated() ?
      ETrackingUniverseOrigin_TrackingUniverseSeated : ETrackingUniverseOrigin_TrackingUniverseStanding)) return false;
  // The runtime event can arrive later; no old-origin snapshot remains usable after the commit.
  return projectionResult(invalidateFrame());
}
static uint32_t limit(void) { return MAX_LAYERS - 2; }
static bool start(void) {
  lovrAssert(connected() && state.inputReady, "openvr: runtime input is not ready");
  if (active()) return true;
  if (!cleanup()) return false;
  lovrOpenVRFrameInit(&state.frame, state.runtime.system, state.runtime.overlay);
  state.main = true;
  state.generation = lovrHeadsetNextSessionGeneration();
  return state.generation != 0;
}

static void features(HeadsetFeatures* output) {
  memset(output, 0, sizeof(*output));
  uint32_t texel[2];
  HmdVector2_t gaze[2];
  struct VR_IVRSystem_FnTable* system = state.runtime.system;
  output->overlay = true;
  output->foveation = lovrGraphicsGetFoveationTexelSize(texel);
  output->foveationEyeTracked = output->foveation && system && system->GetEyeTrackedFoveationCenter &&
    system->GetEyeTrackedFoveationCenter(&gaze[0], &gaze[1]);
  output->layerColor = true;
  output->layerCurve = true;
}

static Texture* newTexture(uint32_t width, uint32_t height, bool stereo) {
  TextureInfo info = {
    .type = stereo ? TEXTURE_ARRAY : TEXTURE_2D,
    .format = FORMAT_RGBA8,
    .width = width, .height = height, .layers = stereo ? 2 : 1,
    .mipmaps = 1, .samples = 1, .srgb = true,
    .usage = TEXTURE_SAMPLE | TEXTURE_RENDER | TEXTURE_TRANSFER,
    .label = "OpenVR panel"
  };
  Texture* texture = lovrTextureCreate(&info);
  if (texture && !lovrGraphicsRegisterSessionTexture(texture)) {
    lovrRelease(texture, lovrTextureDestroy);
    return NULL;
  }
  return texture;
}

static Layer* layerCreate(const LayerInfo* info) {
  lovrAssert(active() && info && info->width && info->height && info->width <= INT32_MAX / 2 && info->height <= INT32_MAX,
    "openvr: invalid panel dimensions or inactive session");
  lovrAssert(info->filter, "openvr: nearest panel filtering is not supported; use the default filter");
  uint32_t created = 0;
  for (Layer* layer = state.all; layer; layer = layer->next) created++;
  lovrAssert(created < limit(), "openvr: the created panel budget is exhausted");
  Layer* layer = lovrCalloc(sizeof(*layer));
  layer->ownership = (LayerHeader) { .ref = 1, .info = *info, .creator = &lovrHeadsetOpenVROps, .generation = state.generation };
  layer->origin = DEVICE_FLOOR;
  layer->orientation[3] = 1.f;
  layer->viewport[2] = info->width;
  layer->viewport[3] = info->height;
  layer->properties = (OpenVRPanelConfig) {
    .textureWidth = info->width * (info->stereo ? 2 : 1), .textureHeight = info->height,
    .viewport = { 0, 0, info->width, info->height },
    .width = 1.f, .height = (float) info->height / info->width,
    .color = { 1.f, 1.f, 1.f, 1.f },
    .colorSpace = EColorSpace_ColorSpace_Gamma,
    .premultiplied = true, .ignoreTextureAlpha = !info->transparent,
    .textureLayout = info->stereo ? OPENVR_PANEL_TEXTURE_SIDE_BY_SIDE_2D : OPENVR_PANEL_TEXTURE_MONO_2D, .filter = OPENVR_PANEL_FILTER_RUNTIME_DEFAULT,
    .order = state.config.overlayOrder,
    .transform = OPENVR_PANEL_ABSOLUTE,
    .origin = seated() ? ETrackingUniverseOrigin_TrackingUniverseSeated : ETrackingUniverseOrigin_TrackingUniverseStanding,
    .pose = { .m = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } }
  };
  layer->next = state.all;
  state.all = layer;
  layer->texture = newTexture(info->width, info->height, info->stereo);
  if (!layer->texture) goto fail;
  layer->output = newTexture(info->width * (info->stereo ? 2 : 1), info->height, false);
  if (!layer->output) goto fail;
  char key[96];
  snprintf(key, sizeof(key), "lovr.panel.%u.%llu", state.generation, (unsigned long long) ++state.serial);
  if (!panelResult(lovrOpenVRPanelCreate(&layer->panel, state.runtime.overlay, key, "LÖVR panel", &layer->properties))) goto fail;
  return layer;
fail:
  lovrRelease(layer, layerDestroy);
  return NULL;
}

static Layer** getLayers(uint32_t* count, bool* main) {
  *count = state.count;
  *main = state.main;
  return state.layers;
}

static bool setLayers(Layer** layers, uint32_t count, bool main) {
  lovrAssert(active() && count <= limit() && (!count || layers), "openvr: invalid layer submission");
  for (uint32_t i = 0; i < count; i++) {
    if (!current(layers[i])) return false;
    for (uint32_t j = 0; j < i; j++) lovrAssert(layers[i] != layers[j], "openvr: duplicate layer submission");
  }
  Layer* previous[MAX_LAYERS];
  uint32_t previousCount = state.count;
  memcpy(previous, state.layers, previousCount * sizeof(*previous));
  for (uint32_t i = 0; i < count; i++) lovrRetain(layers[i]);
  if (count) memmove(state.layers, layers, count * sizeof(*layers));
  state.count = count;
  state.main = main;
  for (uint32_t i = 0; i < previousCount; i++) lovrRelease(previous[i], layerDestroy);
  return true;
}

static bool configure(Layer* layer, OpenVRPanelConfig* properties) {
  if (!current(layer) || !panelResult(lovrOpenVRPanelConfigure(&layer->panel, properties))) return false;
  layer->properties = *properties;
  return true;
}

static Device getOrigin(Layer* layer) { return current(layer) ? layer->origin : DEVICE_FLOOR; }
static void setOrigin(Layer* layer, Device device) {
  if (!current(layer)) return;
  OpenVRPanelConfig properties = layer->properties;
  if (device == DEVICE_FLOOR) properties.transform = OPENVR_PANEL_ABSOLUTE;
  else if (device == DEVICE_HEAD) {
    properties.transform = OPENVR_PANEL_DEVICE_RELATIVE;
    properties.device = k_unTrackedDeviceIndex_Hmd;
  } else {
    lovrSetError("openvr: device attachment is not implemented for this device");
    return;
  }
  if (configure(layer, &properties)) layer->origin = device;
}
static void getPose(Layer* layer, float* position, float* orientation) {
  memset(position, 0, 3 * sizeof(float));
  memset(orientation, 0, 4 * sizeof(float));
  if (!current(layer)) return;
  memcpy(position, layer->position, 3 * sizeof(float));
  memcpy(orientation, layer->orientation, 4 * sizeof(float));
}
static void setPose(Layer* layer, float* position, float* orientation) {
  if (!current(layer)) return;
  for (unsigned i = 0; i < 3; i++) if (!isfinite(position[i])) { lovrSetError("openvr: invalid position"); return; }
  float norm = 0.f;
  for (unsigned i = 0; i < 4; i++) norm += orientation[i] * orientation[i];
  if (!isfinite(norm) || norm < 1e-12f) { lovrSetError("openvr: invalid orientation"); return; }
  float q[4], matrix[16];
  for (unsigned i = 0; i < 4; i++) q[i] = orientation[i] / sqrtf(norm);
  mat4_fromPose(matrix, position, q);
  OpenVRPanelConfig properties = layer->properties;
  for (unsigned row = 0; row < 3; row++) for (unsigned col = 0; col < 4; col++) properties.pose.m[row][col] = matrix[col * 4 + row];
  if (configure(layer, &properties)) {
    memcpy(layer->position, position, sizeof(layer->position));
    memcpy(layer->orientation, q, sizeof(q));
  }
}
static void getDimensions(Layer* layer, float* width, float* height) {
  *width = *height = 0.f;
  if (current(layer)) { *width = layer->properties.width; *height = layer->properties.height; }
}
static void setDimensions(Layer* layer, float width, float height) {
  if (!current(layer)) return;
  OpenVRPanelConfig properties = layer->properties;
  properties.width = width; properties.height = height;
  configure(layer, &properties);
}
static float getCurve(Layer* layer) { return current(layer) ? layer->properties.curve : 0.f; }
static bool setCurve(Layer* layer, float curve) {
  if (!current(layer)) return false;
  OpenVRPanelConfig properties = layer->properties;
  properties.curve = curve;
  return configure(layer, &properties);
}
static void getColor(Layer* layer, float color[4]) {
  memset(color, 0, 4 * sizeof(float));
  if (current(layer)) memcpy(color, layer->properties.color, 4 * sizeof(float));
}
static void setColor(Layer* layer, float color[4]) {
  if (!current(layer)) return;
  OpenVRPanelConfig properties = layer->properties;
  memcpy(properties.color, color, sizeof(properties.color));
  configure(layer, &properties);
}
static void getViewport(Layer* layer, int32_t* viewport) {
  memset(viewport, 0, 4 * sizeof(int32_t));
  if (current(layer)) memcpy(viewport, layer->viewport, 4 * sizeof(int32_t));
}
static void setViewport(Layer* layer, int32_t* viewport) {
  if (!current(layer)) return;
  int64_t x = viewport[0], y = viewport[1];
  int64_t width = viewport[2] ? viewport[2] : (int64_t) layer->ownership.info.width - x;
  int64_t height = viewport[3] ? viewport[3] : (int64_t) layer->ownership.info.height - y;
  if (x < 0 || y < 0 || width <= 0 || height <= 0 ||
      x + width > layer->ownership.info.width || y + height > layer->ownership.info.height) {
    lovrSetError("openvr: invalid per-eye viewport"); return;
  }
  layer->viewportDirty = true;
  layer->viewport[0] = x; layer->viewport[1] = y;
  layer->viewport[2] = width; layer->viewport[3] = height;
}
static Texture* layerTexture(Layer* layer) {
  if (!current(layer)) return NULL;
  if (layer->frozen) { lovrSetError("openvr: immutable layer has already been submitted"); return NULL; }
  return layer->texture;
}
static Pass* layerPass(Layer* layer) {
  Texture* texture = layerTexture(layer);
  if (!texture) return NULL;
  if (!layer->pass) {
    layer->pass = lovrPassCreate("OpenVR panel");
    if (!layer->pass) return NULL;
    if (!lovrGraphicsRegisterSessionPass(layer->pass)) {
      lovrRelease(layer->pass, lovrPassDestroy); layer->pass = NULL; return NULL;
    }
    float clear[4][4] = { 0 };
    LoadAction loads[4] = { LOAD_CLEAR };
    if (!lovrPassSetClear(layer->pass, loads, clear, LOAD_CLEAR, 0.f)) return NULL;
  }
  Canvas canvas = { .color[0].texture = texture, .depthFormat = state.config.stencil ? FORMAT_D24S8 : FORMAT_D32F,
    .samples = state.config.antialias ? 4 : 1 };
  if (!lovrPassSetCanvas(layer->pass, &canvas)) return NULL;
  float view[16] = MAT4_IDENTITY, projection[16];
  mat4_orthographic(projection, 0, layer->ownership.info.width, 0, layer->ownership.info.height, -1.f, 1.f);
  for (unsigned i = 0; i < (layer->ownership.info.stereo ? 2u : 1u); i++) {
    if (!lovrPassSetViewMatrix(layer->pass, i, view) || !lovrPassSetProjection(layer->pass, i, projection)) return NULL;
  }
  return layer->pass;
}

static void physicalDevice(void* instance, uintptr_t output) {
  OpenVRVulkan context = { .runtime = &state.runtime, .enumeratePhysicalDevices = state.enumeratePhysicalDevices };
  VkPhysicalDevice* device = (VkPhysicalDevice*) output;
  *device = VK_NULL_HANDLE;
  VkResult result = lovrOpenVRVulkanGetPhysicalDevice(&context, (VkInstance) instance, device);
  if (result != VK_SUCCESS) lovrSetError("openvr: required Vulkan adapter error %d", result);
}
static uint32_t createInstance(void* info, void* allocator, uintptr_t output, void* getProc) {
  PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr) getProc;
  OpenVRVulkan context = { .runtime = &state.runtime,
    .createInstance = (PFN_vkCreateInstance) get(VK_NULL_HANDLE, "vkCreateInstance") };
  VkResult result = lovrOpenVRVulkanCreateInstance(&context, info, allocator, (VkInstance*) output);
  if (result == VK_SUCCESS) state.enumeratePhysicalDevices = (PFN_vkEnumeratePhysicalDevices) get(*(VkInstance*) output, "vkEnumeratePhysicalDevices");
  return result;
}
static uint32_t createDevice(void* instance, void* info, void* allocator, uintptr_t output, void* getProc) {
  PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr) getProc;
  OpenVRVulkan context = { .runtime = &state.runtime,
    .enumeratePhysicalDevices = (PFN_vkEnumeratePhysicalDevices) get((VkInstance) instance, "vkEnumeratePhysicalDevices"),
    .createDevice = (PFN_vkCreateDevice) get((VkInstance) instance, "vkCreateDevice") };
  VkPhysicalDevice device = VK_NULL_HANDLE;
  VkResult result = lovrOpenVRVulkanGetPhysicalDevice(&context, (VkInstance) instance, &device);
  if (result != VK_SUCCESS) { *(VkDevice*) output = VK_NULL_HANDLE; return result; }
  return lovrOpenVRVulkanCreateDevice(&context, (VkInstance) instance, device, info, allocator, (VkDevice*) output);
}

static bool mainVisible(void) { return !active() || !state.events.sampled || state.events.mainSceneVisible; }
static bool visible(bool* main) {
  if (main) *main = mainVisible();
  return active() && state.events.sampled && state.events.visible;
}
static bool focused(void) { return active() && state.events.sampled && state.events.inputFocus; }
static bool mounted(void) { return active() && state.events.sampled && state.events.activityKnown && state.events.active; }
static bool interactionAllowed(void) {
  return active() && state.inputReady && (!state.events.sampled || state.events.inputFocus);
}
static void clearInteraction(void) {
  lovrOpenVRInputClearButtons(&state.input);
  lovrOpenVRHapticsClear(&state.haptics);
}
static bool pollEvents(void) {
  if (!connected() || !state.inputReady) return false;
  if (!active()) return true;
  VROverlayHandle_t handles[MAX_LAYERS];
  size_t count = 0;
  for (unsigned eye = 0; eye < 2; eye++) if (state.scene.projection.eyes[eye]) handles[count++] = state.scene.projection.eyes[eye];
  for (Layer* layer = state.all; layer; layer = layer->next)
    if (layer->panel.handle) handles[count++] = layer->panel.handle;
  OpenVREventEffects effects;
#ifdef _WIN32
  uint32_t pid = (uint32_t) _getpid();
#else
  uint32_t pid = (uint32_t) getpid();
#endif
  lovrOpenVREventsUpdate(&state.events, &state.runtime, state.inputReady, pid, handles, count, &effects);
  pushEventTransitions(&effects);
  if (!state.events.inputFocus) clearInteraction();
  bool ok = true;
  if ((seated() && effects.invalidateSeated) || (!seated() && effects.invalidateStanding)) {
    ok = projectionResult(invalidateFrame());
    lovrEventPush((Event) { .type = EVENT_RECENTER });
  }
  if (effects.requestQuit) lovrEventPush((Event) { .type = EVENT_QUIT, .data.quit.display = DISPLAY_HEADSET });
  return ok;
}
static EVRInputError hapticPulse(void* context, Device device, float strength, float duration, float frequency) {
  return lovrOpenVRInputVibrate(context, device, strength, duration, frequency);
}
static double frameClock(void* context) { (void) context; return os_get_time(); }

static void traceControllerProfile(unsigned hand, const OpenVRInputHand* sample, char* profile, uint32_t capacity) {
  struct VR_IVRInput_FnTable* input = state.runtime.input;
  struct VR_IVRSystem_FnTable* system = state.runtime.system;
  TrackedDeviceIndex_t index = k_unTrackedDeviceIndexInvalid;
  if (!system->GetStringTrackedDeviceProperty) return;
  VRInputValueHandle_t origin = sample->poses[1].activeOrigin;
  if (!origin) origin = sample->poses[0].activeOrigin;
  if (origin && input->GetOriginTrackedDeviceInfo) {
    InputOriginInfo_t info;
    if (!input->GetOriginTrackedDeviceInfo(origin, &info, sizeof(info))) index = info.trackedDeviceIndex;
  }
  if (index == k_unTrackedDeviceIndexInvalid && system->GetTrackedDeviceIndexForControllerRole) {
    index = system->GetTrackedDeviceIndexForControllerRole(hand ?
      ETrackedControllerRole_TrackedControllerRole_RightHand : ETrackedControllerRole_TrackedControllerRole_LeftHand);
  }
  if (index == k_unTrackedDeviceIndexInvalid) return;
  ETrackedPropertyError error;
  system->GetStringTrackedDeviceProperty(index, ETrackedDeviceProperty_Prop_ControllerType_String, profile, capacity, &error);
  if (error != ETrackedPropertyError_TrackedProp_Success) profile[0] = '\0';
  profile[capacity - 1] = '\0';
}

static void traceInput(OpenVRFrameResult result, EVRInputError error) {
  if (!state.inputTrace.enabled) return;
  const OpenVRFrameSnapshot* frame = &state.frame.snapshot;
  bool focus = interactionAllowed();
  state.inputTrace.frames++;
  state.inputTrace.noHead += !frame->head.valid;
  state.inputTrace.noViews += !frame->eyes[0].pose.valid || !frame->eyes[1].pose.valid;
  state.inputTrace.invalidFrames += result.status == OPENVR_FRAME_INVALID;
  state.inputTrace.inputErrors += error != EVRInputError_VRInputError_None;
  for (unsigned h = 0; h < 2; h++) {
    Device hand = h ? DEVICE_HAND_RIGHT : DEVICE_HAND_LEFT;
    bool down, changed;
    lovrOpenVRInputIsDown(&state.input, hand, BUTTON_TRIGGER, &down, &changed);
    down &= focus;
    state.inputTrace.presses[h] += down && !state.inputTrace.down[h];
    state.inputTrace.down[h] = down;
    float stick[2];
    if (focus && lovrOpenVRInputGetAxis(&state.input, hand, AXIS_THUMBSTICK, stick)) {
      state.inputTrace.stickPeak[h] = fmaxf(state.inputTrace.stickPeak[h], fmaxf(fabsf(stick[0]), fabsf(stick[1])));
    }
  }
  double now = os_get_time();
  if (now < state.inputTrace.next) return;
  state.inputTrace.next = now + 1.;
  struct VR_IVRApplications_FnTable* applications = state.runtime.applications;
  uint32_t scene = applications && applications->GetCurrentSceneProcessId ? applications->GetCurrentSceneProcessId() : 0;
  lovrLog(LOG_INFO, "XR", "OpenVR trace: scene-pid=%u focus=%u frames=%u no-head=%u no-views=%u invalid-frame=%u input-errors=%u (last=%d) prediction=%.3fs",
    scene, focus, state.inputTrace.frames, state.inputTrace.noHead, state.inputTrace.noViews,
    state.inputTrace.invalidFrames, state.inputTrace.inputErrors, error, frame->prediction);
  state.inputTrace.frames = state.inputTrace.noHead = state.inputTrace.noViews = 0;
  state.inputTrace.invalidFrames = state.inputTrace.inputErrors = 0;
  for (unsigned h = 0; h < 2; h++) {
    const OpenVRInputHand* sample = &state.input.hands[h];
    char profile[128] = { 0 };
    traceControllerProfile(h, sample, profile, sizeof(profile));
    lovrLog(LOG_INFO, "XR", "OpenVR trace: %s profile=%s grip-pose=%u aim-pose=%u trigger=%u trigger-axis=%u stick=%u presses=%u stick-peak=%.2f",
      h ? "right" : "left", profile[0] ? profile : "unavailable", sample->poses[0].bActive, sample->poses[1].bActive,
      sample->buttons[0].bActive, sample->axes[0].bActive, sample->axes[1].bActive, state.inputTrace.presses[h],
      state.inputTrace.stickPeak[h]);
    state.inputTrace.presses[h] = 0;
    state.inputTrace.stickPeak[h] = 0.f;
  }
}

static bool update(void) {
  lovrAssert(active(), "openvr: frame update requires an active session");
  ETrackingUniverseOrigin origin = seated() ? ETrackingUniverseOrigin_TrackingUniverseSeated : ETrackingUniverseOrigin_TrackingUniverseStanding;
  state.scene.captured = false;
  state.scene.prepared = false;
  state.scene.requested = false;
  state.scene.overlaid = false;
  OpenVRFrameResult result = lovrOpenVRFrameUpdate(&state.frame, origin, frameClock, NULL);
  state.inputSerial = 0;
  const OpenVRFrameSnapshot* frame = &state.frame.snapshot;
  if (result.status != OPENVR_FRAME_RUNTIME_ERROR && frame->serial) {
    // Controller actions do not require valid eye timing or a predicted HMD pose.
    bool fallback = result.status == OPENVR_FRAME_INVALID;
    if (fallback && !projectionResult(lovrOpenVRProjectionHide(&state.scene.projection))) {
      lovrOpenVRInputClear(&state.input);
      return false;
    }
    EVRInputError error = lovrOpenVRInputUpdate(&state.input, frame->origin, fallback ? 0.f : frame->prediction);
    traceInput(result, error);
    if (error != EVRInputError_VRInputError_None) return failInputUpdate("action snapshot", error);
    if (!interactionAllowed()) {
      clearInteraction();
      state.inputSerial = frame->serial;
      return true;
    }
    for (unsigned hand = 0; hand < 2; hand++) {
      if (!state.input.hands[hand].poses[0].bActive && !state.input.hands[hand].poses[1].bActive)
        lovrOpenVRHapticsCancel(&state.haptics, hand ? DEVICE_HAND_RIGHT : DEVICE_HAND_LEFT);
    }
    error = lovrOpenVRHapticsTick(&state.haptics, state.generation, os_get_time(), hapticPulse, &state.input);
    if (error != EVRInputError_VRInputError_None) return failInputUpdate("deferred haptic", error);
    state.inputSerial = frame->serial;
    return true;
  }
  lovrOpenVRInputClear(&state.input);
  traceInput(result, EVRInputError_VRInputError_None);
  OpenVRProjectionResult hidden = invalidateFrame();
  if (result.status == OPENVR_FRAME_RUNTIME_ERROR) {
    lovrSetError("openvr: frame update error %d (overlay %d); scene hide: %s eye %u error %d (cleanup %d)",
      result.status, result.error, hidden.operation ? hidden.operation : "ok", hidden.eye, hidden.error, hidden.cleanupError);
    return false;
  }
  return projectionResult(hidden);
}
static bool scaledDimensions(uint32_t sourceWidth, uint32_t sourceHeight, uint32_t* width, uint32_t* height) {
  return scaleDimensions(sourceWidth, sourceHeight, state.config.supersample, width, height);
}
static void dimensions(uint32_t* width, uint32_t* height) {
  *width = *height = 0;
  if (state.frame.snapshot.width && state.frame.snapshot.height)
    scaledDimensions(state.frame.snapshot.width, state.frame.snapshot.height, width, height);
}
static float* refreshRates(uint32_t* count) { *count = 0; return NULL; }
static float refreshRate(void) { return state.frame.snapshot.frequency; }
static bool setRefreshRate(float rate) { (void) rate; return false; }
static void getFoveation(FoveationLevel* level, bool* dynamic, FoveationMode* mode) {
  *level = state.foveationLevel;
  *dynamic = state.foveationDynamic;
  *mode = state.foveationMode;
}
// The runtime never adjusts the level, so a dynamic request is recorded but changes nothing.
static bool setFoveation(FoveationLevel level, bool dynamic, FoveationMode mode) {
  uint32_t texel[2];
  if (level != FOVEATION_NONE && !lovrGraphicsGetFoveationTexelSize(texel)) return false;
  state.foveationLevel = level;
  state.foveationDynamic = level != FOVEATION_NONE && dynamic;
  state.foveationMode = level != FOVEATION_NONE ? mode : FOVEATION_FIXED;
  return true;
}
static bool getFoveationOverlay(void) { return state.foveationOverlay; }
static bool setFoveationOverlay(bool enabled) {
  uint32_t texel[2];
  if (enabled && !lovrGraphicsGetFoveationTexelSize(texel)) return false;
  state.foveationOverlay = enabled;
  return true;
}
// SteamVR's reprojection reasons and motion smoothing flag, which the C header does not declare.
#define REPROJECTION_REASONS 0x03u
#define REPROJECTION_MOTION 0x08u
static bool frameTiming(HeadsetFrameTiming* timing) {
  if (!active() || !state.frame.stats.valid) return false;
  timing->interval = state.frame.stats.interval;
  timing->work = state.frame.work;
  timing->prediction = state.frame.stats.prediction;
  timing->skipped = state.frame.stats.skipped;
  struct VR_IVRCompositor_FnTable* compositor = state.runtime.compositor;
  Compositor_FrameTiming frame = { .m_nSize = sizeof(frame) };
  if (compositor && compositor->GetFrameTiming && compositor->GetFrameTiming(&frame, 0)) {
    timing->runtime = true;
    timing->compositor.frame = frame.m_nFrameIndex;
    timing->compositor.presents = frame.m_nNumFramePresents;
    timing->compositor.mispresented = frame.m_nNumMisPresented;
    timing->compositor.dropped = frame.m_nNumDroppedFrames;
    timing->compositor.gpu = frame.m_flCompositorRenderGpuMs / 1000.;
    timing->compositor.cpu = frame.m_flCompositorRenderCpuMs / 1000.;
    timing->compositor.reprojecting = (frame.m_nReprojectionFlags & (REPROJECTION_REASONS | REPROJECTION_MOTION)) != 0;
  }
  return true;
}
static bool isHDR(void) { return false; }
static bool passthroughSupported(PassthroughMode mode) { (void) mode; return false; }
static PassthroughMode passthrough(void) { return PASSTHROUGH_TRANSPARENT; }
static bool setPassthrough(PassthroughMode mode) { (void) mode; return false; }
static uint32_t viewCount(void) { return active() ? 2 : 0; }
static bool pose(Device device, float* position, float* orientation) {
  memset(position, 0, 3 * sizeof(float));
  memset(orientation, 0, 4 * sizeof(float));
  if (!active()) return false;
  if (device != DEVICE_HEAD) {
    if (state.inputSerial && lovrOpenVRInputGetPose(&state.input, device, position, orientation)) return true;
    memset(position, 0, 3 * sizeof(float));
    memset(orientation, 0, 4 * sizeof(float));
    return false;
  }
  if (!state.frame.snapshot.head.valid) return false;
  memcpy(position, state.frame.snapshot.head.position, 3 * sizeof(float));
  memcpy(orientation, state.frame.snapshot.head.orientation, 4 * sizeof(float));
  return true;
}
static bool viewPose(uint32_t view, float* position, float* orientation) {
  memset(position, 0, 3 * sizeof(float));
  memset(orientation, 0, 4 * sizeof(float));
  if (view >= 2 || !active() || !state.frame.snapshot.eyes[view].pose.valid) return false;
  memcpy(position, state.frame.snapshot.eyes[view].pose.position, 3 * sizeof(float));
  memcpy(orientation, state.frame.snapshot.eyes[view].pose.orientation, 4 * sizeof(float));
  return true;
}
static bool viewAngles(uint32_t view, float* left, float* right, float* up, float* down) {
  *left = *right = *up = *down = 0.f;
  if (view >= 2 || !active() || !state.frame.updated || !state.frame.snapshot.eyes[view].pose.valid) return false;
  const float* tangents = state.frame.snapshot.eyes[view].tangents;
  *left = -atanf(tangents[0]);
  *right = atanf(tangents[1]);
  *up = -atanf(tangents[2]);
  *down = atanf(tangents[3]);
  return true;
}
static void getClip(float* near, float* far) { *near = state.clipNear; *far = state.clipFar; }
static void setClip(float near, float far) {
  if (!isfinite(near) || near <= 0 || !isfinite(far) || (far != 0 && far <= near)) {
    lovrSetError("openvr: invalid clip distances"); return;
  }
  state.clipNear = near; state.clipFar = far;
}
static void bounds(float* width, float* depth) { *width = *depth = 0.f; }
static bool velocity(Device device, float* linear, float* angular) {
  memset(linear, 0, 3 * sizeof(float)); memset(angular, 0, 3 * sizeof(float));
  if (!active()) return false;
  if (device != DEVICE_HEAD) return state.inputSerial &&
    lovrOpenVRInputGetVelocity(&state.input, device, linear, angular);
  if (!state.frame.snapshot.velocityValid) return false;
  memcpy(linear, state.frame.snapshot.velocity, 3 * sizeof(float));
  memcpy(angular, state.frame.snapshot.angularVelocity, 3 * sizeof(float));
  return true;
}
static bool down(Device device, DeviceButton button, bool* value, bool* changed) {
  *value = *changed = false;
  return interactionAllowed() && state.inputSerial && lovrOpenVRInputIsDown(&state.input, device, button, value, changed);
}
static bool touched(Device device, DeviceButton button, bool* value) {
  *value = false;
  return interactionAllowed() && state.inputSerial && lovrOpenVRInputIsTouched(&state.input, device, button, value);
}
static bool axis(Device device, DeviceAxis axis, float* value) {
  value[0] = 0.f;
  if (axis == AXIS_THUMBSTICK || axis == AXIS_TOUCHPAD) value[1] = 0.f;
  return interactionAllowed() && state.inputSerial && lovrOpenVRInputGetAxis(&state.input, device, axis, value);
}
static bool skeleton(Device device, float* poses, SkeletonSource* source) {
  (void) device; memset(poses, 0, HAND_JOINT_COUNT * 8 * sizeof(float)); *source = SOURCE_UNKNOWN; return false;
}
static bool battery(Device device, float* level, bool* charging) { (void) device; *level = 0.f; *charging = false; return false; }
static Device hapticDevice(Device device) {
  switch (device) {
    case DEVICE_HAND_LEFT_GRIP:
    case DEVICE_HAND_LEFT_POINT: return DEVICE_HAND_LEFT;
    case DEVICE_HAND_RIGHT_GRIP:
    case DEVICE_HAND_RIGHT_POINT: return DEVICE_HAND_RIGHT;
    default: return device;
  }
}
static bool vibrate(Device device, float strength, float duration, float frequency) {
  if (!interactionAllowed()) return false;
  EVRInputError error = lovrOpenVRHapticsSchedule(&state.haptics, state.generation, hapticDevice(device),
    strength, duration, frequency, os_get_time(), hapticPulse, &state.input);
  lovrAssert(error == EVRInputError_VRInputError_None, "openvr: haptic schedule error %d", error);
  return true;
}
static void stopVibration(Device device) {
  EVRInputError error = lovrOpenVRHapticsCancel(&state.haptics, hapticDevice(device));
  if (error) lovrSetError("openvr: haptic cancel error %d", error);
}
static uint64_t* modelKeys(uint32_t* count) { *count = 0; return NULL; }
static struct ModelData* modelData(uint64_t key) { (void) key; return NULL; }
static bool modelPose(struct Model* model, float* position, float* orientation) {
  (void) model; memset(position, 0, 3 * sizeof(float)); memset(orientation, 0, 4 * sizeof(float)); return false;
}
static bool animate(struct Model* model) { (void) model; return false; }
static Texture* background(uint32_t width, uint32_t height, uint32_t layers) { (void) width; (void) height; (void) layers; return NULL; }
// Captures this frame's render state and makes sure every projection-eye image exists.
static bool acquireScene(bool* ready) {
  *ready = false;
  lovrAssert(active(), "openvr: scene rendering requires an active session");
  if (!state.frame.updated || !state.frame.snapshot.head.valid ||
      !state.frame.snapshot.eyes[0].pose.valid || !state.frame.snapshot.eyes[1].pose.valid) return true;
  if (!state.scene.captured) {
    state.scene.render = state.frame.snapshot;
    if (!scaledDimensions(state.frame.snapshot.width, state.frame.snapshot.height,
        &state.scene.render.width, &state.scene.render.height)) return false;
    state.scene.captured = true;
  }
  uint32_t width = state.scene.render.width;
  uint32_t height = state.scene.render.height;
  lovrAssert(width && height, "openvr: scene dimensions are unavailable");
  for (unsigned slot = 0; slot < SCENE_OUTPUTS; slot++) {
    for (unsigned eye = 0; eye < 2; eye++) {
      Texture* output = state.scene.output[slot][eye];
      if (output) {
        const TextureInfo* info = lovrTextureGetInfo(output);
        lovrAssert(info->width == width && info->height == height, "openvr: scene dimensions changed; restart the headset session");
        continue;
      }
      state.scene.output[slot][eye] = newTexture(width, height, false);
      if (!state.scene.output[slot][eye]) return false;
      if (slot == 0 && eye == 0) {
        lovrLog(LOG_INFO, "XR", "OpenVR scene renders %ux%u per eye: the runtime recommends %ux%u, scaled by %g",
          width, height, state.frame.snapshot.width, state.frame.snapshot.height, state.config.supersample);
      }
    }
  }
  if (!state.scene.texture) {
    state.scene.texture = newTexture(width, height, true);
    if (!state.scene.texture) return false;
  }
  *ready = true;
  return true;
}
static bool sceneTexture(Texture** texture) {
  *texture = NULL;
  bool ready;
  if (!acquireScene(&ready)) return false;
  if (!ready) return true;
  *texture = state.scene.texture;
  state.scene.requested = true;
  return true;
}
static bool prepareOverlay(unsigned eye, const OpenVRFoveationEye* view, const uint32_t target[2],
    const uint32_t texel[2], const uint32_t size[2], const uint8_t* density) {
  if (!state.scene.overlay[eye]) {
    TextureInfo info = {
      .type = TEXTURE_2D, .format = FORMAT_RGBA8,
      .width = size[0], .height = size[1], .layers = 1, .mipmaps = 1, .samples = 1,
      .usage = TEXTURE_SAMPLE | TEXTURE_TRANSFER,
      .label = "OpenVR foveation overlay"
    };
    state.scene.overlay[eye] = lovrTextureCreate(&info);
    if (!state.scene.overlay[eye]) return false;
    if (!lovrGraphicsRegisterSessionTexture(state.scene.overlay[eye])) {
      lovrRelease(state.scene.overlay[eye], lovrTextureDestroy);
      state.scene.overlay[eye] = NULL;
      return false;
    }
  }
  if (!state.scene.overlayImage) state.scene.overlayImage = lovrImageCreateRaw(size[0], 2 * size[1], FORMAT_RGBA8, false);
  if (!state.scene.overlayImage) return false;
  uint8_t* texels = lovrImageGetLayerData(state.scene.overlayImage, 0, 0);
  size_t stride = (size_t) size[0] * size[1] * OPENVR_FOVEATION_OVERLAY_BYTES;
  lovrAssert(lovrOpenVRFoveationOverlay(view, target, texel, size, density, texels + eye * stride),
    "openvr: the foveation overlay could not be filled");
  uint32_t dstOffset[4] = { 0 };
  uint32_t srcOffset[4] = { 0, eye * size[1], 0, 0 };
  uint32_t extent[3] = { size[0], size[1], 1 };
  return lovrTextureSetPixels(state.scene.overlay[eye], state.scene.overlayImage, dstOffset, srcOffset, extent);
}
// Draws each eye's overlay over the image it rendered, before SteamVR receives it.
static bool drawOverlay(Texture** outputs) {
  Pass* passes[2];
  for (unsigned eye = 0; eye < 2; eye++) {
    if (!state.scene.overlayPass[eye]) {
      state.scene.overlayPass[eye] = lovrPassCreate("OpenVR foveation overlay");
      if (!state.scene.overlayPass[eye]) return false;
      if (!lovrGraphicsRegisterSessionPass(state.scene.overlayPass[eye])) {
        lovrRelease(state.scene.overlayPass[eye], lovrPassDestroy);
        state.scene.overlayPass[eye] = NULL;
        return false;
      }
    }
    Pass* pass = state.scene.overlayPass[eye];
    float clear[4][4] = { 0 };
    LoadAction loads[4] = { LOAD_KEEP };
    Canvas canvas = { .color[0].texture = outputs[eye], .samples = 1 };
    if (!lovrPassSetClear(pass, loads, clear, LOAD_DISCARD, 0.f) || !lovrPassSetCanvas(pass, &canvas) ||
        !lovrPassFill(pass, state.scene.overlay[eye])) return false;
    passes[eye] = pass;
  }
  return lovrGraphicsSubmit(passes, 2);
}
static bool prepareFoveation(Texture** foveation) {
  *foveation = NULL;
  if (state.foveationLevel == FOVEATION_NONE) return true;
  uint32_t target[2] = { state.scene.render.width, state.scene.render.height };
  uint32_t texel[2], size[2];
  lovrAssert(lovrGraphicsGetFoveationTexelSize(texel) && lovrOpenVRFoveationMapSize(target, texel, size),
    "openvr: the foveation map has no valid size");
  if (!state.scene.foveation) {
    TextureInfo info = {
      .type = TEXTURE_ARRAY, .format = FORMAT_RG8,
      .width = size[0], .height = size[1], .layers = 2, .mipmaps = 1, .samples = 1,
      .usage = TEXTURE_FOVEATION | TEXTURE_TRANSFER,
      .label = "OpenVR foveation"
    };
    state.scene.foveation = lovrTextureCreate(&info);
    if (!state.scene.foveation) return false;
    if (!lovrGraphicsRegisterSessionTexture(state.scene.foveation)) {
      lovrRelease(state.scene.foveation, lovrTextureDestroy);
      state.scene.foveation = NULL;
      return false;
    }
  }
  // The CPU image stacks both eyes vertically; multiview selects the corresponding array layer.
  if (!state.scene.foveationMap) state.scene.foveationMap = lovrImageCreateRaw(size[0], 2 * size[1], FORMAT_RG8, false);
  if (!state.scene.foveationMap) return false;
  HmdVector2_t gaze[2] = { 0 };
  struct VR_IVRSystem_FnTable* system = state.frame.system;
  bool tracked = state.foveationMode == FOVEATION_EYE_TRACKED && system && system->GetEyeTrackedFoveationCenter && system->GetEyeTrackedFoveationCenter(&gaze[0], &gaze[1]);
  uint8_t* texels = lovrImageGetLayerData(state.scene.foveationMap, 0, 0);
  size_t stride = (size_t) size[0] * size[1] * OPENVR_FOVEATION_TEXEL_BYTES;
  for (unsigned eye = 0; eye < 2; eye++) {
    OpenVRFoveationEye view = { .gaze = { gaze[eye].v[0], gaze[eye].v[1] }, .tracked = tracked };
    memcpy(view.tangents, state.scene.render.eyes[eye].tangents, sizeof(view.tangents));
    lovrAssert(lovrOpenVRFoveationFill(state.foveationLevel, &view, target, texel, size, texels + eye * stride),
      "openvr: the foveation map could not be filled");
    uint32_t dstOffset[4] = { 0, 0, eye, 0 };
    uint32_t srcOffset[4] = { 0, eye * size[1], 0, 0 };
    uint32_t extent[3] = { size[0], size[1], 1 };
    if (!lovrTextureSetPixels(state.scene.foveation, state.scene.foveationMap, dstOffset, srcOffset, extent)) return false;
    if (state.foveationOverlay && !prepareOverlay(eye, &view, target, texel, size, texels + eye * stride)) return false;
  }
  state.scene.overlaid = state.foveationOverlay;
  *foveation = state.scene.foveation;
  return true;
}
static bool foveationTexture(Texture** texture) {
  *texture = NULL;
  bool ready;
  if (state.foveationLevel == FOVEATION_NONE) return true;
  if (!acquireScene(&ready)) return false;
  if (!ready) return true;
  if (!state.scene.prepared) return prepareFoveation(texture);
  *texture = state.scene.foveation;
  return true;
}
static bool scenePass(Pass** pass) {
  *pass = NULL;
  bool ready;
  if (!acquireScene(&ready)) return false;
  if (!ready) return true;
  if (state.scene.prepared) { *pass = state.scene.pass; return true; }
  if (!state.scene.pass) {
    state.scene.pass = lovrPassCreate("OpenVR scene");
    if (!state.scene.pass) return false;
    if (!lovrGraphicsRegisterSessionPass(state.scene.pass)) {
      lovrRelease(state.scene.pass, lovrPassDestroy);
      state.scene.pass = NULL;
      return false;
    }
  }
  float clear[4][4] = { 0 };
  LoadAction loads[4] = { LOAD_CLEAR };
  if (!lovrPassSetClear(state.scene.pass, loads, clear, LOAD_CLEAR, 0.f)) return false;
  Texture* foveation;
  if (!prepareFoveation(&foveation)) return false;
  // Array multiview preserves the shader's view index as well as each eye's camera.
  Canvas canvas = { .color[0].texture = state.scene.texture, .foveation = foveation,
    .depthFormat = state.config.stencil ? FORMAT_D24S8 : FORMAT_D32F,
    .samples = state.config.antialias ? 4 : 1 };
  if (!lovrPassSetCanvas(state.scene.pass, &canvas)) return false;
  for (unsigned eye = 0; eye < 2; eye++) {
    float view[16], projection[16];
    mat4_init(view, state.scene.render.eyes[eye].pose.matrix);
    mat4_invert(view);
    if (!lovrOpenVRFrameProjection(state.scene.render.eyes[eye].tangents, state.clipNear, state.clipFar, projection) ||
        !lovrPassSetViewMatrix(state.scene.pass, eye, view) || !lovrPassSetProjection(state.scene.pass, eye, projection)) return false;
  }
  state.scene.prepared = true;
  state.scene.requested = true;
  *pass = state.scene.pass;
  return true;
}
static bool depthTexture(Texture** texture) { *texture = NULL; return false; }
static bool handoff(const gpu_external_image* image, void* data) {
  Layer* layer = data;
  VRVulkanTextureData_t vulkan = {
    .m_nImage = image->image, .m_pDevice = (VkDevice) image->device,
    .m_pPhysicalDevice = (VkPhysicalDevice) image->physicalDevice,
    .m_pInstance = (VkInstance) image->instance, .m_pQueue = (VkQueue) image->queue,
    .m_nQueueFamilyIndex = image->queueFamily, .m_nWidth = image->width,
    .m_nHeight = image->height, .m_nFormat = image->format, .m_nSampleCount = image->samples
  };
  Texture_t texture = { .handle = &vulkan, .eType = ETextureType_TextureType_Vulkan, .eColorSpace = EColorSpace_ColorSpace_Gamma };
  EVROverlayError error = state.runtime.overlay->SetOverlayTexture(layer->panel.handle, &texture);
  lovrAssert(error == EVROverlayError_VROverlayError_None, "openvr: texture submission error %d", error);
  return true;
}
// The eyes stay visible while they are reconfigured, so a failure after configuration hides them rather
// than leave a new transform showing an earlier frame's texture.
static bool abandonScene(void) {
  char error[1024];
  snprintf(error, sizeof(error), "%s", lovrGetError());
  OpenVRProjectionResult hidden = lovrOpenVRProjectionHide(&state.scene.projection);
  lovrSetError("%s; rollback: %s eye %u error %d (cleanup %d)", error,
    hidden.operation ? hidden.operation : "ok", hidden.eye, hidden.error, hidden.cleanupError);
  return false;
}
static bool submitScene(void) {
  OpenVRProjection* projection = &state.scene.projection;
  Texture** outputs = state.scene.output[state.scene.outputSlot];
  bool rendered = state.scene.prepared;
  if (!state.main || !state.scene.requested || !state.scene.captured || !state.scene.texture || !outputs[0] || !outputs[1] ||
      !state.scene.render.head.valid || !state.scene.render.eyes[0].pose.valid || !state.scene.render.eyes[1].pose.valid) {
    return !(projection->eyes[0] || projection->eyes[1]) || projectionResult(lovrOpenVRProjectionHide(projection));
  }
  OpenVRProjectionConfig config = {
    .origin = state.scene.render.origin,
    .colorSpace = EColorSpace_ColorSpace_Gamma,
    .order = state.config.overlayOrder
  };
  for (unsigned eye = 0; eye < 2; eye++) {
    const OpenVRFrameEye* view = &state.scene.render.eyes[eye];
    if (!lovrOpenVRProjectionEye(&view->transform, view->tangents, &config.views[eye], &config.frusta[eye])) {
      lovrSetError("openvr: scene eye %u has an invalid pose or frustum", eye);
      return false;
    }
  }
  if (!projection->eyes[0] && !projection->eyes[1]) {
    char keys[2][96];
    unsigned long long serial = (unsigned long long) ++state.serial;
    for (unsigned eye = 0; eye < 2; eye++) snprintf(keys[eye], sizeof(keys[eye]), "lovr.scene.%u.%llu.%u", state.generation, serial, eye);
    const char* keyPointers[2] = { keys[0], keys[1] };
    const char* names[2] = { "LÖVR scene left", "LÖVR scene right" };
    if (!projectionResult(lovrOpenVRProjectionCreate(projection, state.runtime.overlay, keyPointers, names, &config))) return false;
  }
  if (!projection->eyes[0] || !projection->eyes[1]) {
    lovrSetError("openvr: partial scene overlay creation requires a headset session restart");
    return false;
  }
  if (!projectionResult(lovrOpenVRProjectionConfigure(projection, &config))) return false;
  uint32_t extent[3] = { state.scene.render.width, state.scene.render.height, 1 };
  for (unsigned eye = 0; eye < 2; eye++) {
    uint32_t source[4] = { 0, 0, eye, 0 }, target[4] = { 0 };
    if (!lovrTextureCopy(state.scene.texture, outputs[eye], source, target, extent)) return abandonScene();
  }
  // Both copies precede the diagnostic draws so the right-eye copy cannot overwrite its tint.
  if (rendered && state.scene.overlaid && !drawOverlay(outputs)) return abandonScene();
  for (unsigned eye = 0; eye < 2; eye++) {
    OpenVRProjectionHandoff handoff = { .projection = projection, .eye = eye };
    if (!lovrGraphicsHandoffTexture(outputs[eye], lovrOpenVRProjectionHandoff, &handoff, NULL)) {
      if (handoff.result.status != OPENVR_PROJECTION_OK) projectionResult(handoff.result);
      return abandonScene();
    }
  }
  state.scene.outputSlot = (state.scene.outputSlot + 1) % SCENE_OUTPUTS;
  OpenVRProjectionResult shown = lovrOpenVRProjectionShow(projection);
  if (shown.status == OPENVR_PROJECTION_OK) return true;
  projectionResult(shown);
  return abandonScene();
}

// A panel stays visible while it is reconfigured, so a failed copy or handoff hides it rather than leave
// new properties showing an earlier frame's texture.
static bool abandonPanel(Layer* layer) {
  char error[1024];
  snprintf(error, sizeof(error), "%s", lovrGetError());
  OpenVRPanelResult hidden = lovrOpenVRPanelHide(&layer->panel);
  lovrSetError("%s; rollback: %s error %d", error, hidden.operation ? hidden.operation : "ok", hidden.error);
  return false;
}

static bool submitFrame(void) {
  bool ok = submitScene();
  char sceneError[1024] = { 0 };
  if (!ok) snprintf(sceneError, sizeof(sceneError), "%s", lovrGetError());
  OpenVRPanelResult omitted = { .status = OPENVR_PANEL_OK };
  for (Layer* layer = state.all; layer; layer = layer->next) {
    bool included = false;
    for (uint32_t i = 0; i < state.count; i++) included |= state.layers[i] == layer;
    if (!included && layer->panel.handle) {
      OpenVRPanelResult hidden = lovrOpenVRPanelHide(&layer->panel);
      if (hidden.status != OPENVR_PANEL_OK) {
        if (omitted.status == OPENVR_PANEL_OK) omitted = hidden;
        else omitted.cleanupError = hidden.error;
      }
    }
  }
  if (omitted.status != OPENVR_PANEL_OK) {
    lovrSetError("%s; openvr: omitted panel: %s error %d (cleanup %d)", ok ? "openvr: scene submitted" : sceneError,
      omitted.operation ? omitted.operation : "hide", omitted.error, omitted.cleanupError);
    return false;
  }
  if (!ok) { lovrSetError("%s", sceneError); return false; }
  for (uint32_t i = 0; i < state.count; i++) {
    Layer* layer = state.layers[i];
    if (!current(layer)) return false;
    OpenVRPanelConfig properties = layer->properties;
    if (!lovrOpenVRProjectionPanelOrder(state.config.overlayOrder, i, &properties.order)) {
      lovrSetError("openvr: overlay sort order overflow"); return false;
    }
    if (!configure(layer, &properties)) return false;
    if (!layer->frozen || layer->viewportDirty) {
      uint32_t extent[3] = { layer->ownership.info.width, layer->ownership.info.height, 1 };
      for (uint32_t eye = 0; eye < (layer->ownership.info.stereo ? 2u : 1u); eye++) {
        uint32_t source[4] = { layer->viewport[0], layer->viewport[1], eye, 0 };
        uint32_t target[4] = { eye * extent[0], 0, 0, 0 };
        uint32_t crop[3] = { layer->viewport[2], layer->viewport[3], 1 };
        if (crop[0] == extent[0] && crop[1] == extent[1]) {
          if (!lovrTextureCopy(layer->texture, layer->output, source, target, extent)) return abandonPanel(layer);
        } else if (!lovrTextureBlit(layer->texture, layer->output, source, target, crop, extent, FILTER_LINEAR)) return abandonPanel(layer);
      }
      if (!lovrGraphicsHandoffTexture(layer->output, handoff, layer, NULL)) return abandonPanel(layer);
      layer->viewportDirty = false;
      layer->submitted = true;
      layer->frozen = layer->ownership.info.immutable;
    }
    if (!panelResult(lovrOpenVRPanelShow(&layer->panel))) return false;
  }
  return true;
}
static bool submit(void) {
  lovrAssert(active(), "openvr: presentation is stopped");
  bool ok = submitFrame();
  lovrOpenVRFrameSubmitted(&state.frame, os_get_time());
  return ok;
}
static void setDevicePose(Device device, float* position, float* orientation) { (void) device; (void) position; (void) orientation; }
static void setButton(Device device, DeviceButton button, bool down) { (void) device; (void) button; (void) down; }
static double displayTime(void) { return state.frame.snapshot.displayTime; }
static double displayPeriod(void) { return state.frame.snapshot.displayPeriod; }
static double deltaTime(void) { return state.frame.snapshot.delta; }

static void willExit(void) {
  lovrOpenVREventsAcknowledgeExit(&state.events, &state.runtime);
}

const HeadsetOps lovrHeadsetOpenVROps = {
  .WillExit = willExit,
  .HeadsetInit = init,
  .HeadsetDestroy = destroy,
  .HeadsetConnect = connect,
  .HeadsetDisconnect = disconnect,
  .HeadsetIsConnected = connected,
  .HeadsetGetResolutionInfo = resolutionInfo,
  .HeadsetSetSupersample = setSupersample,
  .HeadsetGetName = name,
  .HeadsetGetDriver = driver,
  .HeadsetGetFeatures = features,
  .HeadsetGetLayerLimit = limit,
  .HeadsetGetOrigin = headsetOrigin,
  .HeadsetGetRecenterStatus = getRecenterStatus,
  .HeadsetGetRecenterSpace = recenterSpace,
  .HeadsetRecenter = recenter,
  .HeadsetStart = start,
  .HeadsetStop = stop,
  .HeadsetIsActive = active,
  .HeadsetGetSessionGeneration = generation,
  .HeadsetIsMainSessionVisible = mainVisible,
  .HeadsetIsVisible = visible,
  .HeadsetIsFocused = focused,
  .HeadsetIsMounted = mounted,
  .HeadsetPollEvents = pollEvents,
  .HeadsetUpdate = update,
  .HeadsetGetDisplayDimensions = dimensions,
  .HeadsetGetRefreshRates = refreshRates,
  .HeadsetGetRefreshRate = refreshRate,
  .HeadsetSetRefreshRate = setRefreshRate,
  .HeadsetGetFoveation = getFoveation,
  .HeadsetSetFoveation = setFoveation,
  .HeadsetGetFrameTiming = frameTiming,
  .HeadsetGetFoveationOverlay = getFoveationOverlay,
  .HeadsetSetFoveationOverlay = setFoveationOverlay,
  .HeadsetIsHDR = isHDR,
  .HeadsetIsPassthroughSupported = passthroughSupported,
  .HeadsetGetPassthrough = passthrough,
  .HeadsetSetPassthrough = setPassthrough,
  .HeadsetGetViewCount = viewCount,
  .HeadsetGetViewPose = viewPose,
  .HeadsetGetViewAngles = viewAngles,
  .HeadsetGetClipDistance = getClip,
  .HeadsetSetClipDistance = setClip,
  .HeadsetGetBoundsDimensions = bounds,
  .HeadsetGetPose = pose,
  .HeadsetGetVelocity = velocity,
  .HeadsetIsDown = down,
  .HeadsetIsTouched = touched,
  .HeadsetGetAxis = axis,
  .HeadsetGetSkeleton = skeleton,
  .HeadsetGetBattery = battery,
  .HeadsetVibrate = vibrate,
  .HeadsetStopVibration = stopVibration,
  .HeadsetGetModelKeys = modelKeys,
  .HeadsetNewModelData = modelData,
  .HeadsetGetModelPose = modelPose,
  .HeadsetAnimate = animate,
  .HeadsetSetBackground = background,
  .HeadsetGetLayers = getLayers,
  .HeadsetSetLayers = setLayers,
  .HeadsetGetTexture = sceneTexture,
  .HeadsetGetFoveationTexture = foveationTexture,
  .HeadsetGetPass = scenePass,
  .HeadsetSubmit = submit,
  .HeadsetSetPose = setDevicePose,
  .HeadsetSetButton = setButton,
  .LayerCreate = layerCreate,
  .LayerDestroy = layerDestroy,
  .LayerGetOrigin = getOrigin,
  .LayerSetOrigin = setOrigin,
  .LayerGetPose = getPose,
  .LayerSetPose = setPose,
  .LayerGetDimensions = getDimensions,
  .LayerSetDimensions = setDimensions,
  .LayerGetCurve = getCurve,
  .LayerSetCurve = setCurve,
  .LayerGetColor = getColor,
  .LayerSetColor = setColor,
  .LayerGetViewport = getViewport,
  .LayerSetViewport = setViewport,
  .LayerGetTexture = layerTexture,
  .LayerGetPass = layerPass,
  .HeadsetGetVulkanPhysicalDevice = physicalDevice,
  .HeadsetCreateVulkanInstance = createInstance,
  .HeadsetCreateVulkanDevice = createDevice,
  .HeadsetGetDisplayTime = displayTime,
  .HeadsetGetDisplayPeriod = displayPeriod,
  .HeadsetGetDeltaTime = deltaTime,
  .HeadsetGetDepthTexture = depthTexture
};
