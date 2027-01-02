#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define canonicalize libcCanonicalize
#include <math.h>
#undef canonicalize
#include "test.h"
#include "../../src/modules/graphics/graphics.c"
#define LOVR_LAYER_GRAPHICS_HARNESS
#define main graphicsSessionMain
#define gpu_copy_textures unused_copy_textures
#define gpu_copy_buffer_texture unused_copy_buffer_texture
#define gpu_buffer_flush unused_buffer_flush
#define gpu_sync unused_sync
#define gpu_stream_begin unused_stream_begin
#define gpu_stream_end unused_stream_end
#define gpu_submit unused_submit
#define os_get_time unused_get_time
#define gpu_render_begin unused_render_begin
#define gpu_render_end unused_render_end
#define gpu_set_viewport unused_set_viewport
#define gpu_set_scissor unused_set_scissor
#define gpu_push_constants unused_push_constants
#define gpu_bind_pipeline unused_bind_pipeline
#define gpu_bind_bundles unused_bind_bundles
#define gpu_bind_vertex_buffers unused_bind_vertex_buffers
#define gpu_draw unused_draw
#define gpu_pipeline_init_graphics unused_pipeline_init_graphics
#define gpu_bundle_write unused_bundle_write
#include "graphics_session.c"
#undef main
#undef gpu_copy_textures
#undef gpu_copy_buffer_texture
#undef gpu_buffer_flush
#undef gpu_sync
#undef gpu_stream_begin
#undef gpu_stream_end
#undef gpu_submit
#undef os_get_time
#undef gpu_render_begin
#undef gpu_render_end
#undef gpu_set_viewport
#undef gpu_set_scissor
#undef gpu_push_constants
#undef gpu_bind_pipeline
#undef gpu_bind_bundles
#undef gpu_bind_vertex_buffers
#undef gpu_draw
#undef gpu_pipeline_init_graphics
#undef gpu_bundle_write
#include "../../src/modules/headset/openvr_frame.c"
#include "headset/openvr_projection.h"
#define result(...) projectionHelperResult(__VA_ARGS__)
#define runtimeResult projectionRuntimeResult
#include "../../src/modules/headset/openvr_projection.c"
#undef runtimeResult
#undef result
#include "headset/openvr_overlay.h"
#define lovrOpenVRPanelCreate testedPanelCreate
#define lovrOpenVRPanelConfigure testedPanelConfigure
#define lovrOpenVRPanelShow testedPanelShow
#define lovrOpenVRPanelHide testedPanelHide
#define lovrOpenVRPanelDestroy testedPanelDestroy
OpenVRPanelResult testedPanelConfigure(OpenVRPanel* panel, const OpenVRPanelConfig* config);
OpenVRPanelResult testedPanelHide(OpenVRPanel* panel);
OpenVRPanelResult testedPanelDestroy(OpenVRPanel* panel);
#include "../../src/modules/headset/openvr_overlay.c"
#undef lovrOpenVRPanelCreate
#undef lovrOpenVRPanelConfigure
#undef lovrOpenVRPanelShow
#undef lovrOpenVRPanelHide
#undef lovrOpenVRPanelDestroy
#define LOVR_OPENVR_VALIDATE_CONFIG
#define state vrState
#define LOVR_OPENVR_GRAPHICS_HARNESS
#include "headset/openvr_assets.h"
static OpenVRAssetsResult backendAssetsResolve(bool shared, const OpenVRAssetsProvider* provider);
#define lovrOpenVRAssetsResolve backendAssetsResolve
#include "../../src/modules/headset/headset_openvr.c"
#undef lovrOpenVRAssetsResolve
static void checkRuntimeShutdown(void);
#include "openvr_backend.c"
#undef state

static unsigned textureCreates;
static gpu_texture_info temporaryColorInfo, temporaryDepthInfo;
size_t gpu_sizeof_texture(void) { return sizeof(gpu_texture); }
bool gpu_texture_init(gpu_texture* texture, gpu_texture_info* info) {
  if (info->format == GPU_FORMAT_D24S8) temporaryDepthInfo = *info;
  if (info->format == GPU_FORMAT_RGBA8 && info->samples > 1) temporaryColorInfo = *info;
  textureCreates++;
  *texture = (gpu_texture) { 0 };
  return true;
}
bool gpu_texture_init_view(gpu_texture* texture, gpu_texture_view_info* info) {
  if (!runtimeAlive || !info->source || info->source->destroyed) abort();
  *texture = (gpu_texture) { .view = true }; liveViews++; return true;
}
void gpu_texture_destroy(gpu_texture* texture) {
  if (!runtimeAlive || texture->destroyed) abort();
  if (texture->view) liveViews--;
  texture->destroyed = true; textureDestroys++; deferredDestroys++;
}
bool gpu_wait_idle(void) { return !prepareFails; }
bool gpu_prepare_teardown(void) { return !prepareFails; }
bool gpu_quiesce_locked(void) { return !prepareFails; }
void gpu_flush_deferred(void) { deferredDestroys = 0; drainCalls++; }
void gpu_flush_deferred_after_idle(void) { deferredDestroys = 0; drainCalls++; }
bool lovrHeadsetIsActive(void) { return true; }
const float* lovrHeadsetGetFoveationOffsets(void) { return NULL; }
double lovrHeadsetGetDisplayTime(void) { return 0.; }

static unsigned frameWaits, graphicsEvent, overlayPolls;
// The scene application's signals, as an overlay application always sees them.
static bool graphicsDashboard;
static bool OPENVR_FNTABLE_CALLTYPE graphicsInputAvailable(void) { return false; }
static bool OPENVR_FNTABLE_CALLTYPE graphicsPause(void) { return true; }
static bool OPENVR_FNTABLE_CALLTYPE graphicsDashboardVisible(void) { return graphicsDashboard; }
static bool OPENVR_FNTABLE_CALLTYPE graphicsOverlayPoll(VROverlayHandle_t handle, struct VREvent_t* event, uint32_t size) {
  (void) event; (void) size;
  if (!handle) abort();
  overlayPolls++; return false;
}
static bool OPENVR_FNTABLE_CALLTYPE graphicsPoll(struct VREvent_t* event, uint32_t size) {
  (void) size;
  if (!graphicsEvent) return false;
  *event = (struct VREvent_t) { .eventType = graphicsEvent }; graphicsEvent = 0; return true;
}
static bool invalidTiming, fatalWait;
static float sceneScale = 1.f;
static uint32_t sceneSamples = 4;
static uint32_t sceneWidth = 64, sceneHeight = 32;
static double frameNow;
static float framePhotons = .003f;
double os_get_time(void) { return frameNow; }
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeWait(uint32_t timeout) {
  if (!timeout || timeout > 100) abort();
  frameWaits++; frameNow += 1. / 90.;
  return fatalWait ? EVROverlayError_VROverlayError_RequestFailed : EVROverlayError_VROverlayError_None;
}
static float OPENVR_FNTABLE_CALLTYPE runtimeProperty(TrackedDeviceIndex_t device, ETrackedDeviceProperty property, ETrackedPropertyError* error) {
  (void) device; *error = ETrackedPropertyError_TrackedProp_Success;
  return property == ETrackedDeviceProperty_Prop_DisplayFrequency_Float ? 90.f : framePhotons;
}
static bool OPENVR_FNTABLE_CALLTYPE runtimeVsync(float* elapsed, uint64_t* counter) { *elapsed = invalidTiming ? NAN : .001f; *counter = 1; return true; }
static void OPENVR_FNTABLE_CALLTYPE runtimeDimensions(uint32_t* width, uint32_t* height) { *width = 64; *height = 32; }
static void OPENVR_FNTABLE_CALLTYPE runtimeTracking(ETrackingUniverseOrigin origin, float prediction, TrackedDevicePose_t* poses, uint32_t count) {
  (void) origin; if (prediction <= 0.f || count != 1) abort();
  *poses = (TrackedDevicePose_t) { .bPoseIsValid = true, .bDeviceIsConnected = true,
    .mDeviceToAbsoluteTracking = { .m = { { 1, 0, 0, 0 }, { 0, 1, 0, 1.5f }, { 0, 0, 1, 0 } } } };
}
static HmdMatrix34_t OPENVR_FNTABLE_CALLTYPE runtimeEye(EVREye eye) {
  return (HmdMatrix34_t) { .m = { { 1, 0, 0, eye ? .03f : -.03f }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };
}
static void OPENVR_FNTABLE_CALLTYPE runtimeFrustum(EVREye eye, float* left, float* right, float* top, float* bottom) {
  *left = eye ? -.9f : -1.1f; *right = eye ? 1.2f : .8f; *top = -1.3f; *bottom = .7f;
}
static Compositor_FrameTiming compositorFrame;
static bool OPENVR_FNTABLE_CALLTYPE runtimeFrameTiming(Compositor_FrameTiming* timing, uint32_t framesAgo) {
  if (framesAgo != 0 || timing->m_nSize != sizeof(*timing)) abort();
  *timing = compositorFrame;
  return true;
}
static struct VR_IVRCompositor_FnTable runtimeCompositor = { .GetFrameTiming = runtimeFrameTiming };
static unsigned gazeQueries;
static bool gazeTracked = true;
static bool OPENVR_FNTABLE_CALLTYPE runtimeGaze(HmdVector2_t* left, HmdVector2_t* right) {
  gazeQueries++;
  *left = (HmdVector2_t) { { -.5f, .25f } };
  *right = (HmdVector2_t) { { .5f, .25f } };
  return gazeTracked;
}
static struct VR_IVRSystem_FnTable runtimeSystem = { .GetFloatTrackedDeviceProperty = runtimeProperty,
  .GetTimeSinceLastVsync = runtimeVsync, .GetRecommendedRenderTargetSize = runtimeDimensions,
  .GetDeviceToAbsoluteTrackingPose = runtimeTracking, .GetEyeToHeadTransform = runtimeEye, .GetProjectionRaw = runtimeFrustum,
  .GetEyeTrackedFoveationCenter = runtimeGaze,
  .PollNextEvent = graphicsPoll, .AcknowledgeQuit_Exiting = backendAck,
  .IsInputAvailable = graphicsInputAvailable, .ShouldApplicationPause = graphicsPause };

static unsigned sceneCopies, sceneSubmissions, panelCopies, panelSubmissions;
static uint32_t sceneCopiedEyes[2];
static gpu_texture* sceneCopiedOutputs[2];
static uintptr_t sceneHanded[2];
static bool traceScene;
static unsigned renderBegins, renderEnds, recordedDraws, cameraBinds, diagnosticDraws;
static bool insideRender;
static gpu_canvas recordedCanvas;
static gpu_pipeline_info recordedPipeline;
static Camera uploadedCameras[2];
static uint32_t cameraOffset;

bool gpu_pipeline_init_graphics(gpu_pipeline* pipeline, gpu_program_info* program, gpu_pipeline_info* info, bool* slow) {
  (void) pipeline; (void) program;
  pipelineCreates++;
  recordedPipeline = *info;
  if (slow) *slow = false;
  return true;
}
void gpu_bundle_write(gpu_bundle** bundles, gpu_bundle_info* info, uint32_t count) {
  unused_bundle_write(bundles, info, count);
  for (uint32_t i = 0; i < count; i++) {
    for (uint32_t j = 0; j < info[i].count; j++) {
      gpu_binding* binding = &info[i].bindings[j];
      if (binding->number == 1 && binding->type == GPU_SLOT_UNIFORM_BUFFER_DYNAMIC) {
        memcpy(uploadedCameras, (char*) binding->buffer.object->pointer + binding->buffer.offset, sizeof(uploadedCameras));
      }
    }
  }
}
void gpu_render_begin(gpu_stream* stream, gpu_canvas* canvas, gpu_timestamp_writes* timestamps) {
  (void) stream; (void) timestamps;
  if (insideRender) abort();
  recordedCanvas = *canvas;
  renderBegins++;
  insideRender = true;
}
void gpu_render_end(gpu_stream* stream, gpu_canvas* canvas, gpu_timestamp_writes* timestamps, int32_t* offsets, uint32_t offsetCount) {
  (void) stream; (void) canvas; (void) timestamps; (void) offsets; (void) offsetCount;
  if (!insideRender) abort();
  renderEnds++;
  insideRender = false;
}
void gpu_set_viewport(gpu_stream* stream, float viewport[4], float depthRange[2]) { (void) stream; (void) viewport; (void) depthRange; }
void gpu_set_scissor(gpu_stream* stream, uint32_t scissor[4]) { (void) stream; (void) scissor; }
void gpu_push_constants(gpu_stream* stream, gpu_shader* shader, void* data, uint32_t size) { (void) stream; (void) shader; (void) data; (void) size; }
void gpu_bind_pipeline(gpu_stream* stream, gpu_pipeline* pipeline, gpu_pipeline_type type) {
  (void) stream; (void) pipeline;
  if (!insideRender || type != GPU_PIPELINE_GRAPHICS) abort();
}
void gpu_bind_bundles(gpu_stream* stream, gpu_shader* shader, gpu_bundle** bundles, uint32_t first, uint32_t count, uint32_t* offsets, uint32_t offsetCount) {
  (void) stream; (void) shader; (void) bundles; (void) count;
  if (!insideRender) abort();
  if (first == 0) {
    if (offsetCount != 2) abort();
    cameraOffset = offsets[0];
    cameraBinds++;
  }
}
void gpu_bind_vertex_buffers(gpu_stream* stream, gpu_buffer** buffers, uint32_t* offsets, uint32_t first, uint32_t count) {
  (void) stream; (void) buffers; (void) offsets; (void) first; (void) count;
  if (!insideRender) abort();
}
void gpu_draw(gpu_stream* stream, uint32_t vertices, uint32_t instances, uint32_t first, uint32_t baseInstance) {
  (void) stream; (void) instances; (void) first; (void) baseInstance;
  if (!insideRender || vertices != 3) abort();
  recordedDraws++;
  if (recordedCanvas.color[0].texture != vrState.scene.texture->renderView && !recordedCanvas.color[0].resolve) {
    if (sceneCopies != 2 || sceneSubmissions || diagnosticDraws >= 2 ||
        recordedCanvas.color[0].texture != vrState.scene.output[vrState.scene.outputSlot][diagnosticDraws]->renderView) abort();
    diagnosticDraws++;
  }
}

void gpu_copy_textures(gpu_stream* stream, gpu_texture* src, gpu_texture* dst, uint32_t source[4], uint32_t target[4], uint32_t extent[3]) {
  (void) stream;
  if (traceScene && vrState.all && src == vrState.all->texture->gpu && dst == vrState.all->output->gpu) {
    if (source[2] || target[2] || extent[0] != 64 || extent[1] != 32 || extent[2] != 1) abort();
    panelCopies++; return;
  }
  if (!traceScene || source[2] >= 2 || sceneCopies >= 2 || sceneSubmissions || src != vrState.scene.texture->gpu || dst != vrState.scene.output[vrState.scene.outputSlot][source[2]]->gpu ||
      source[0] || source[1] || source[3] || target[0] || target[1] || target[2] || target[3] ||
      extent[0] != sceneWidth || extent[1] != sceneHeight || extent[2] != 1) abort();
  sceneCopiedEyes[sceneCopies] = source[2];
  sceneCopiedOutputs[sceneCopies++] = dst;
}
typedef struct {
  gpu_buffer* buffer;
  uint32_t offset, pitch, width, height, eye, bytes;
} RecordedUpload;
static RecordedUpload uploads[4];
static unsigned uploadCount, foveationUploads;
static uint32_t foveationEyes[2];

// SetPixels records the GPU copy before filling its buffer, so bytes are checked when submission flushes it.
void gpu_buffer_flush(gpu_buffer* buffer, uint32_t offset, uint32_t extent) {
  (void) offset; (void) extent;
  unsigned pending = 0;
  for (unsigned i = 0; i < uploadCount; i++) {
    RecordedUpload upload = uploads[i];
    if (upload.buffer != buffer) { uploads[pending++] = upload; continue; }
    Image* image = upload.bytes == OPENVR_FOVEATION_TEXEL_BYTES ? vrState.scene.foveationMap : vrState.scene.overlayImage;
    uint8_t* pixels = lovrImageGetLayerData(image, 0, 0);
    for (uint32_t y = 0; y < upload.height; y++) {
      uint8_t* source = pixels + ((upload.eye * upload.height + y) * upload.width) * upload.bytes;
      uint8_t* target = (uint8_t*) buffer->pointer + upload.offset + y * upload.pitch * upload.bytes;
      if (memcmp(source, target, upload.width * upload.bytes)) abort();
    }
  }
  uploadCount = pending;
}
void gpu_copy_buffer_texture(gpu_stream* stream, gpu_buffer* src, gpu_texture* dst, uint32_t srcOffset, uint32_t dstOffset[4], uint32_t extent[3], uint32_t texelsPerRow) {
  (void) stream;
  Texture* map = vrState.scene.foveation;
  unsigned eye = dstOffset[2], bytes = OPENVR_FOVEATION_TEXEL_BYTES;
  if (map && dst == map->gpu) {
    if (foveationUploads >= 2 || dstOffset[0] || dstOffset[1] || dstOffset[2] >= 2 || dstOffset[3] ||
        extent[0] != map->info.width || extent[1] != map->info.height || extent[2] != 1) abort();
    foveationEyes[foveationUploads++] = dstOffset[2];
  } else {
    eye = vrState.scene.overlay[1] && dst == vrState.scene.overlay[1]->gpu;
    bytes = OPENVR_FOVEATION_OVERLAY_BYTES;
    if (!map || !vrState.scene.overlay[eye] || dst != vrState.scene.overlay[eye]->gpu || dstOffset[0] || dstOffset[1] || dstOffset[2] || dstOffset[3] ||
        extent[0] != map->info.width || extent[1] != map->info.height || extent[2] != 1) abort();
  }
  if (uploadCount >= COUNTOF(uploads)) abort();
  uploads[uploadCount++] = (RecordedUpload) { src, srcOffset, texelsPerRow, extent[0], extent[1], eye, bytes };
}
void gpu_sync(gpu_stream* stream, gpu_barrier* barriers, uint32_t count) { (void) stream; (void) barriers; (void) count; }
gpu_stream* gpu_stream_begin(const char* label) { (void) label; return (gpu_stream*) 1; }
bool gpu_stream_end(gpu_stream* stream) { return stream != NULL; }
bool gpu_submit(gpu_stream** streams, uint32_t count, uint32_t tick) { (void) streams; (void) count; (void) tick; return true; }
bool gpu_texture_get_external_image(gpu_texture* texture, gpu_external_image* image) {
  if (!traceScene || !texture || texture->view || texture->destroyed) return false;
  *image = (gpu_external_image) { .instance = 1, .physicalDevice = 2, .device = 3, .queue = 4,
    .queueFamily = 5, .image = (uintptr_t) texture,
     .width = texture == (vrState.all ? vrState.all->output->gpu : NULL) ? 64 : sceneWidth,
     .height = texture == (vrState.all ? vrState.all->output->gpu : NULL) ? 32 : sceneHeight, .samples = 1, .format = VK_FORMAT_R8G8B8A8_SRGB };
  return true;
}
bool gpu_texture_external_barrier(gpu_stream* stream, gpu_texture* texture, bool begin) {
  (void) stream; (void) begin; return texture && !texture->destroyed;
}

static bool runtimeHideFails, runtimeDestroyFails;
static unsigned runtimeDestroyCalls, runtimeHideCalls, shutdownDrainBaseline;
static unsigned projectionCreates, failProjectionCreate, runtimeCreates;
static bool projectionMode, failSceneConfigure, failSceneHandoff, failSceneShow, failSceneHide, failPanelHide;
static unsigned failSceneHandoffEye;
static bool panelVisible, showAttempted;
static unsigned sceneHideCalls, runtimeShowCalls, runtimeFlagCalls;
static HmdMatrix34_t submittedPoses[2];
static VROverlayProjection_t submittedFrusta[2];
static Texture* runtimeBacking;
static Pass* runtimePass;

static void checkRuntimeShutdown(void) {
  if (runtimeBacking && (!runtimeBacking->sessionDead || !runtimePass->sessionDead ||
      deferredDestroys || drainCalls <= shutdownDrainBaseline)) abort();
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeCreate(char* key, char* name, VROverlayHandle_t* handle) {
  if (!key || !name) abort();
  runtimeCreates++;
  if (projectionMode && strstr(key, ".scene.")) {
    if (++projectionCreates == failProjectionCreate) return EVROverlayError_VROverlayError_RequestFailed;
    *handle = 80 + projectionCreates;
  } else *handle = 73;
  return EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeDestroy(VROverlayHandle_t handle) {
  if ((!projectionMode && handle != 73) || (runtimeBacking && handle != 73 && (!lovrTextureIsValid(runtimeBacking) || !lovrPassIsValid(runtimePass)))) abort();
  runtimeDestroyCalls++;
  return runtimeDestroyFails ? EVROverlayError_VROverlayError_RequestFailed : EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeHide(VROverlayHandle_t handle) {
  if (!projectionMode && handle != 73) abort();
  runtimeHideCalls++;
  if (handle == 73) {
    if (failPanelHide) return EVROverlayError_VROverlayError_InvalidHandle;
    panelVisible = false;
  } else {
    sceneHideCalls++;
    if (failSceneHide && showAttempted && handle == 81) return EVROverlayError_VROverlayError_InvalidHandle;
  }
  return runtimeHideFails ? EVROverlayError_VROverlayError_RequestFailed : EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeShow(VROverlayHandle_t handle) {
  runtimeShowCalls++;
  if (handle == 73) panelVisible = true;
  if (failSceneShow && handle == 82) { showAttempted = true; return EVROverlayError_VROverlayError_RequestFailed; }
  return EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeFlag(VROverlayHandle_t handle, VROverlayFlags flag, bool enabled) {
  (void) handle; (void) flag; (void) enabled; runtimeFlagCalls++; return EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeColor(VROverlayHandle_t handle, float r, float g, float b) {
  (void) handle; (void) r; (void) g; (void) b; return EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeFloat(VROverlayHandle_t handle, float value) { (void) handle; (void) value; return EVROverlayError_VROverlayError_None; }
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeOrder(VROverlayHandle_t handle, uint32_t value) { (void) handle; (void) value; return EVROverlayError_VROverlayError_None; }
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeSpace(VROverlayHandle_t handle, EColorSpace value) { (void) handle; (void) value; return EVROverlayError_VROverlayError_None; }
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeBounds(VROverlayHandle_t handle, VRTextureBounds_t* value) { (void) handle; (void) value; return EVROverlayError_VROverlayError_None; }
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeAbsolute(VROverlayHandle_t handle, ETrackingUniverseOrigin origin, HmdMatrix34_t* pose) {
  (void) handle; (void) origin; (void) pose; return EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeRelative(VROverlayHandle_t handle, TrackedDeviceIndex_t device, HmdMatrix34_t* pose) {
  (void) handle; (void) device; (void) pose; return EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeProjection(VROverlayHandle_t handle, ETrackingUniverseOrigin origin,
    HmdMatrix34_t* pose, VROverlayProjection_t* frustum, EVREye eye) {
  if (!projectionMode || handle != 81u + (unsigned) eye || origin != ETrackingUniverseOrigin_TrackingUniverseStanding) abort();
  if (failSceneConfigure) return EVROverlayError_VROverlayError_RequestFailed;
  submittedPoses[eye] = *pose;
  submittedFrusta[eye] = *frustum;
  return EVROverlayError_VROverlayError_None;
}
static EVROverlayError OPENVR_FNTABLE_CALLTYPE runtimeTexture(VROverlayHandle_t handle, Texture_t* texture) {
  VRVulkanTextureData_t* image = texture->handle;
  if (handle == 73) {
    if (!vrState.all || image->m_nImage != (uintptr_t) vrState.all->output->gpu || !externalHandoff) abort();
    panelSubmissions++; return EVROverlayError_VROverlayError_None;
  }
  unsigned eye = sceneSubmissions++;
  bool unlocked = mtx_trylock(&state.lock) == thrd_success;
  if (unlocked) mtx_unlock(&state.lock);
  if (unlocked || !externalHandoff || sceneCopies != 2 ||
      (vrState.scene.prepared && vrState.scene.overlaid && diagnosticDraws != 2) || eye >= 2 || handle != 81 + eye ||
      texture->eType != ETextureType_TextureType_Vulkan || texture->eColorSpace != EColorSpace_ColorSpace_Gamma ||
      image->m_nImage != (uintptr_t) vrState.scene.output[vrState.scene.outputSlot][eye]->gpu || image->m_nWidth != sceneWidth || image->m_nHeight != sceneHeight ||
      image->m_nFormat != VK_FORMAT_R8G8B8A8_SRGB || image->m_nSampleCount != 1 ||
      (uintptr_t) image->m_pInstance != 1 || (uintptr_t) image->m_pPhysicalDevice != 2 ||
      (uintptr_t) image->m_pDevice != 3 || (uintptr_t) image->m_pQueue != 4 || image->m_nQueueFamilyIndex != 5) abort();
  if (failSceneHandoff && eye == failSceneHandoffEye) return EVROverlayError_VROverlayError_RequestFailed;
  sceneHanded[eye] = image->m_nImage;
  return EVROverlayError_VROverlayError_None;
}
static struct VR_IVROverlay_FnTable runtimeAPI = {
  .CreateOverlay = runtimeCreate, .DestroyOverlay = runtimeDestroy, .HideOverlay = runtimeHide, .ShowOverlay = runtimeShow,
  .PollNextOverlayEvent = graphicsOverlayPoll,
  .SetOverlayFlag = runtimeFlag, .SetOverlayColor = runtimeColor, .SetOverlayAlpha = runtimeFloat,
  .SetOverlaySortOrder = runtimeOrder, .SetOverlayWidthInMeters = runtimeFloat, .SetOverlayTexelAspect = runtimeFloat,
  .SetOverlayCurvature = runtimeFloat, .SetOverlayTextureColorSpace = runtimeSpace, .SetOverlayTextureBounds = runtimeBounds,
  .SetOverlayTransformAbsolute = runtimeAbsolute, .SetOverlayTransformTrackedDeviceRelative = runtimeRelative,
  .SetOverlayTransformProjection = runtimeProjection, .SetOverlayTexture = runtimeTexture, .WaitFrameSync = runtimeWait,
  .IsDashboardVisible = graphicsDashboardVisible
};

static bool retainedGraphics(void) {
  runtimeAlive = true;
  textureDestroys = 0;
  prepareFails = false;
  memset(&vrState, 0, sizeof(vrState));
  HeadsetConfig config = { .overlay = true, .origin = ORIGIN_FLOOR, .supersample = 1.f };
  CHECK(init(&config) && connect() && start());
  vrState.runtime.overlay = &runtimeAPI;
  Texture* probe = rootTexture();
  lovrRelease(probe, lovrTextureDestroy);
  state.features.formats[FORMAT_RGBA8][1] = GPU_FEATURE_SAMPLE | GPU_FEATURE_RENDER;
  LayerInfo layerInfo = { .width = 64, .height = 64, .stereo = true, .filter = true };
  Layer* layer = layerCreate(&layerInfo);
  CHECK(layer);
  Layer* selective = layerCreate(&layerInfo);
  CHECK(selective);
  Texture* selectiveRoot = selective->texture;
  lovrRetain(selectiveRoot);
  prepareFails = true;
  lovrRelease(selective, layerDestroy);
  CHECK(selective->orphan && lovrTextureIsValid(selectiveRoot));
  CHECK(lovrTextureIsValid(layer->texture) && current(layer));
  prepareFails = false;
  CHECK(lovrGraphicsQuiesceSessionResources() && retireLayer(selective));
  CHECK(lovrGraphicsDrainSessionResources());
  CHECK(selectiveRoot->sessionDead && lovrTextureIsValid(layer->texture) && current(layer));
  lovrRelease(selectiveRoot, lovrTextureDestroy);
  selective = layerCreate(&layerInfo);
  CHECK(selective);
  lovrRelease(selective, layerDestroy);
  CHECK(lovrTextureIsValid(layer->texture) && current(layer));
  CHECK(layer->texture->info.type == TEXTURE_ARRAY && layer->texture->info.layers == 2);
  CHECK(layer->output->info.type == TEXTURE_2D && layer->output->info.width == 128);
  CHECK(layer->output->info.srgb && layer->output->info.samples == 1);
  CHECK(layer->properties.textureLayout == OPENVR_PANEL_TEXTURE_SIDE_BY_SIDE_2D);
  CHECK(layer->properties.textureWidth == 128 && layer->properties.viewport[2] == 64);
  CHECK(layer->viewport[2] == 64 && layer->viewport[3] == 64);
  layer->pass = lovrPassCreate("retained OpenVR pass");
  CHECK(layer->pass && lovrGraphicsRegisterSessionPass(layer->pass));
  trackTexture(layer->pass, layer->texture, GPU_PHASE_SHADER_FRAGMENT, GPU_CACHE_TEXTURE);
  Texture* root = layer->texture;
  Pass* pass = layer->pass;
  lovrRetain(root); lovrRetain(pass);
  TextureViewInfo info = { .type = TEXTURE_2D, .layerCount = 1, .levelCount = 1 };
  Texture* view = lovrTextureCreateView(root, &info);
  CHECK(view);
  Texture* nested = lovrTextureCreateView(view, &info);
  CHECK(nested);
  runtimeBacking = root;
  runtimePass = pass;
  shutdownDrainBaseline = drainCalls;
  unsigned shutdownBaseline = shutdowns;
  unsigned destroyBaseline = runtimeDestroyCalls;
  externalHandoff = true;
  CHECK(!disconnect() && connected() && shutdowns == shutdownBaseline);
  CHECK(runtimeDestroyCalls == destroyBaseline && lovrTextureIsValid(root) && lovrPassIsValid(pass));
  externalHandoff = false;
  prepareFails = true;
  CHECK(!disconnect() && connected());
  CHECK(lovrTextureIsValid(root) && lovrPassIsValid(pass));
  prepareFails = false;
  runtimeHideFails = runtimeDestroyFails = true;
  unsigned beforeFailure = textureDestroys;
  unsigned hideBaseline = runtimeHideCalls;
  CHECK(!disconnect() && connected() && layer->panel.handle == 73);
  CHECK(shutdowns == shutdownBaseline && !active() && !generation());
  CHECK(runtimeDestroyCalls > destroyBaseline && runtimeHideCalls > hideBaseline);
  CHECK(!current(layer) && !start());
  CHECK(lovrTextureIsValid(root) && lovrTextureIsValid(layer->output) && lovrPassIsValid(pass));
  CHECK(!view->sessionDead && !nested->sessionDead && textureDestroys == beforeFailure);
  runtimeHideFails = runtimeDestroyFails = false;
  CHECK(disconnect() && shutdowns == shutdownBaseline + 1);
  runtimeBacking = NULL;
  runtimePass = NULL;
  CHECK(root->sessionDead && view->sessionDead && nested->sessionDead && pass->sessionDead);
  CHECK(!checkPassSession(pass) && !lovrTextureIsValid(root));
  CHECK(!sessionTextures && !sessionPasses);
  runtimeAlive = false;
  unsigned destroyed = textureDestroys;
  lovrRelease(layer, layerDestroy);
  lovrRelease(nested, lovrTextureDestroy);
  lovrRelease(view, lovrTextureDestroy);
  lovrRelease(root, lovrTextureDestroy);
  lovrRelease(pass, lovrPassDestroy);
  CHECK(textureDestroys == destroyed);
  runtimeAlive = true;
  return true;
}

static bool panelCanvas(void) {
  runtimeAlive = true;
  prepareFails = runtimeHideFails = runtimeDestroyFails = false;
  memset(&vrState, 0, sizeof(vrState));
  HeadsetConfig config = { .overlay = true, .origin = ORIGIN_FLOOR, .stencil = true, .antialias = true, .supersample = 1.f };
  CHECK(init(&config) && connect() && start());
  vrState.runtime.overlay = &runtimeAPI;
  Texture* probe = rootTexture();
  lovrRelease(probe, lovrTextureDestroy);
  state.features.sampleCounts = 1 | 4;
  state.features.formats[FORMAT_RGBA8][1] = GPU_FEATURE_SAMPLE | GPU_FEATURE_RENDER;
  state.features.formats[FORMAT_D24S8][0] = GPU_FEATURE_RENDER;
  LayerInfo info = { .width = 64, .height = 32, .stereo = true, .filter = true, .transparent = true };
  Layer* budget[MAX_LAYERS];
  unsigned hidesBefore = runtimeHideCalls;
  for (unsigned i = 0; i < limit(); i++) CHECK((budget[i] = layerCreate(&info)));
  CHECK(runtimeHideCalls == hidesBefore);
  unsigned texturesBefore = textureCreates, overlaysBefore = runtimeCreates;
  Layer* registryBefore = vrState.all;
  unsigned refsBefore = atomic_load(&budget[0]->ownership.ref);
  CHECK(!layerCreate(&info) && strstr(lovrGetError(), "panel budget"));
  CHECK(textureCreates == texturesBefore && runtimeCreates == overlaysBefore && vrState.all == registryBefore &&
    atomic_load(&budget[0]->ownership.ref) == refsBefore && runtimeHideCalls == hidesBefore);
  overlayPolls = 0;
  CHECK(pollEvents() && overlayPolls == limit());
  vrState.scene.projection.eyes[0] = 81; vrState.scene.projection.eyes[1] = 82;
  overlayPolls = 0;
  CHECK(pollEvents() && overlayPolls == MAX_LAYERS);
  vrState.scene.projection.eyes[0] = vrState.scene.projection.eyes[1] = 0;
  runtimeDestroyFails = true;
  lovrRelease(budget[0], layerDestroy);
  CHECK(vrState.all && !layerCreate(&info));
  overlayPolls = 0;
  CHECK(pollEvents() && overlayPolls == limit());
  runtimeDestroyFails = false;
  Layer* orphan = vrState.all;
  while (orphan && !orphan->orphan) orphan = orphan->next;
  CHECK(orphan && retireLayer(orphan));
  CHECK((budget[0] = layerCreate(&info)));
  lovrRelease(budget[1], layerDestroy);
  overlaysBefore = runtimeCreates;
  CHECK((budget[1] = layerCreate(&info)) && runtimeCreates == overlaysBefore + 1);
  for (unsigned i = 1; i < limit(); i++) lovrRelease(budget[i], layerDestroy);
  Layer* layer = budget[0];
  CHECK(layer);
  Pass* pass = layerPass(layer);
  CHECK(pass && pass->views == 2 && pass->width == 64 && pass->height == 32);
  CHECK(pass->canvas.color[0].texture == layer->texture && pass->canvas.samples == 4);
  CHECK(pass->canvas.depthFormat == FORMAT_D24S8 && pass->tempDepth && pass->tempColor[0]);
  CHECK(pass->target.color[0].resolve == layer->texture->renderView && pass->target.depth.texture);
  CHECK(pass->pipeline->info.depth.test == GPU_COMPARE_GEQUAL && pass->pipeline->info.depth.write);
  LoadAction loads[4] = { 0 }, depthLoad;
  float clears[4][4] = { { 1, 1, 1, 1 } }, depthClear = 1.f;
  lovrPassGetClear(pass, loads, clears, &depthLoad, &depthClear);
  CHECK(loads[0] == LOAD_CLEAR && depthLoad == LOAD_CLEAR && depthClear == 0.f);
  CHECK(clears[0][0] == 0.f && clears[0][1] == 0.f && clears[0][2] == 0.f && clears[0][3] == 0.f);
  float expected[16], observed[16], identity[16] = MAT4_IDENTITY;
  mat4_orthographic(expected, 0, 64, 0, 32, -1.f, 1.f);
  for (unsigned eye = 0; eye < 2; eye++) {
    CHECK(lovrPassGetViewMatrix(pass, eye, observed) && !memcmp(observed, identity, sizeof(observed)));
    CHECK(lovrPassGetProjection(pass, eye, observed) && !memcmp(observed, expected, sizeof(observed)));
  }
  CHECK(layerPass(layer) == pass && pass->views == 2);
  lovrRetain(pass);
  CHECK(disconnect() && pass->sessionDead && !pass->target.depth.texture && !pass->target.color[0].texture);
  lovrRelease(layer, layerDestroy);
  lovrRelease(pass, lovrPassDestroy);
  CHECK(!sessionTextures && !sessionPasses);
  return true;
}

static bool sceneCanvas(void) {
  runtimeAlive = true;
  sceneWidth = (uint32_t) (64 * sceneScale); sceneHeight = (uint32_t) (32 * sceneScale);
  projectionMode = traceScene = true;
  projectionCreates = failProjectionCreate = sceneCopies = sceneSubmissions = 0;
  prepareFails = runtimeHideFails = runtimeDestroyFails = false;
  memset(&vrState, 0, sizeof(vrState));
  HeadsetConfig config = { .overlay = true, .origin = ORIGIN_FLOOR, .stencil = true, .antialias = sceneSamples > 1, .supersample = 1.f };
  CHECK(init(&config) && connect() && start());
  vrState.runtime.overlay = &runtimeAPI;
  Texture* probe = rootTexture();
  lovrRelease(probe, lovrTextureDestroy);
  state.features.sampleCounts = 1 | 4;
  state.features.formats[FORMAT_RGBA8][1] = GPU_FEATURE_SAMPLE | GPU_FEATURE_RENDER;
  state.features.formats[FORMAT_D24S8][0] = GPU_FEATURE_RENDER;
  CHECK(lovrHeadsetOpenVROps.HeadsetSetSupersample && lovrHeadsetOpenVROps.HeadsetSetSupersample(sceneScale));
  lovrOpenVRFrameInit(&vrState.frame, &runtimeSystem, &runtimeAPI);
  frameWaits = 0; frameNow = 1.;
  unsigned actionsBefore = actionUpdates;
  CHECK(update() && frameWaits == 1 && vrState.frame.updated);
  CHECK(actionUpdates == actionsBefore + 1 && vrState.inputSerial == vrState.frame.snapshot.serial);
  failActions = true;
  CHECK(vibrate(DEVICE_HAND_LEFT, .5f, 1.f, 120.f));
  CHECK(!update() && !vrState.inputSerial && !vrState.haptics.hands[0].active);
  CHECK(strstr(lovrGetError(), "action snapshot"));
  failActions = false;
  CHECK(update() && vrState.inputSerial == vrState.frame.snapshot.serial);
  invalidTiming = true;
  actionsBefore = actionUpdates;
  CHECK(update() && actionUpdates == actionsBefore + 1 && vrState.inputSerial == vrState.frame.snapshot.serial);
  invalidTiming = false;
  CHECK(update() && vrState.inputSerial == vrState.frame.snapshot.serial);
  activeInputPose = true;
  CHECK(update() && vibrate(DEVICE_HAND_LEFT, .5f, 1.f, 120.f));
  failHaptic = true;
  frameNow += .03;
  CHECK(!update() && !vrState.inputSerial && !vrState.haptics.hands[0].active);
  CHECK(strstr(lovrGetError(), "deferred haptic"));
  failHaptic = false;
  CHECK(update() && vibrate(DEVICE_HAND_LEFT, .5f, 1.f, 120.f));
  activeInputPose = false;
  CHECK(update() && !vrState.haptics.hands[0].active);
  vrState.events.sampled = true;
  vrState.events.inputFocus = false;
  actionsBefore = actionUpdates;
  vrState.haptics.hands[0].active = true;
  CHECK(update() && actionUpdates == actionsBefore + 1 && vrState.inputSerial && !vrState.haptics.hands[0].active);
  vrState.events.inputFocus = true;
  CHECK(update() && actionUpdates == actionsBefore + 2 && vrState.inputSerial);
  unsigned pacedFrames = frameWaits;
  OpenVRFrameSnapshot* frame = &vrState.frame.snapshot;
  frame->origin = ETrackingUniverseOrigin_TrackingUniverseStanding;
  frame->width = 64; frame->height = 32; frame->head.valid = true;
  for (unsigned eye = 0; eye < 2; eye++) {
    frame->eyes[eye].pose.valid = true;
    float eyeToWorld[16] = { 0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, eye ? .03f : -.03f, 1.5f, 2, 1 };
    memcpy(frame->eyes[eye].pose.matrix, eyeToWorld, sizeof(eyeToWorld));
    frame->eyes[eye].transform = (HmdMatrix34_t) { .m = { { 0, 0, 1, eye ? .03f : -.03f }, { 0, 1, 0, 1.5f }, { -1, 0, 0, 2 } } };
    float tangents[4] = { eye ? -.9f : -1.1f, eye ? 1.2f : .8f, -1.3f, .7f };
    memcpy(frame->eyes[eye].tangents, tangents, sizeof(tangents));
  }
  OpenVRFrameSnapshot captured = *frame;
  Pass* pass;
  CHECK(scenePass(&pass) && pass && pass->views == 2 && pass->canvas.samples == sceneSamples);
  CHECK(!lovrHeadsetOpenVROps.HeadsetSetSupersample(sceneScale * 2.f));
  CHECK(vrState.config.supersample == sceneScale);
  CHECK(pass->pipeline->info.viewCount == 2 && !pass->canvas.stereo);
  CHECK(pass->tempDepth && pass->tempColor[0] == (sceneSamples > 1) && pass->canvas.depthFormat == FORMAT_D24S8);
  Texture** outputs = vrState.scene.output[vrState.scene.outputSlot];
  Texture* root;
  CHECK(sceneTexture(&root) && root && root->info.type == TEXTURE_ARRAY && root->info.layers == 2);
  CHECK(root == vrState.scene.texture && root->info.samples == 1 && root->ref == 2);
  CHECK(root->info.width == sceneWidth && root->info.height == sceneHeight);
  CHECK(temporaryDepthInfo.size[0] == sceneWidth && temporaryDepthInfo.size[1] == sceneHeight);
  if (sceneSamples > 1) CHECK(temporaryColorInfo.size[0] == sceneWidth && temporaryColorInfo.size[1] == sceneHeight);
  CHECK(temporaryDepthInfo.type == GPU_TEXTURE_ARRAY && temporaryDepthInfo.size[2] == 2 && temporaryDepthInfo.samples == sceneSamples);
  if (sceneSamples > 1) CHECK(temporaryColorInfo.type == GPU_TEXTURE_ARRAY && temporaryColorInfo.size[2] == 2 && temporaryColorInfo.samples == sceneSamples);
  CHECK(pass->canvas.color[0].texture == root && !pass->canvas.stereo);
  CHECK(sceneSamples > 1 ? pass->target.color[0].resolve == root->renderView :
    pass->target.color[0].texture == root->renderView && !pass->target.color[0].resolve);
  CHECK(pass->target.color[0].clear[3] == 0.f && pass->target.depth.clear == 0.f);
  for (unsigned eye = 0; eye < 2; eye++) {
    for (unsigned slot = 0; slot < SCENE_OUTPUTS; slot++) {
      Texture* output = vrState.scene.output[slot][eye];
      CHECK(output->root == output && output->info.type == TEXTURE_2D && output->info.layers == 1);
      CHECK(output->info.width == sceneWidth && output->info.height == sceneHeight);
    }
    float expected[16], observed[16];
    mat4_init(expected, frame->eyes[eye].pose.matrix); mat4_invert(expected);
    CHECK(lovrPassGetViewMatrix(pass, eye, observed) && !memcmp(expected, observed, sizeof(expected)));
    CHECK(lovrOpenVRFrameProjection(frame->eyes[eye].tangents, .01f, 0.f, expected));
    CHECK(lovrPassGetProjection(pass, eye, observed) && !memcmp(expected, observed, sizeof(expected)));
    float oracle[16], view[16];
    const float* tangents = captured.eyes[eye].tangents;
    mat4_fov(oracle, -atanf(tangents[0]), atanf(tangents[1]), -atanf(tangents[2]), atanf(tangents[3]), .01f, 0.f);
    for (unsigned i = 0; i < 16; i++) CHECK(fabsf(observed[i] - oracle[i]) < 1e-5f);
    CHECK(lovrPassGetViewMatrix(pass, eye, view));
    for (unsigned corner = 0; corner < 4; corner++) {
      float x = tangents[corner & 1];
      float y = -tangents[2 + (corner >> 1)];
      // A 90-degree yaw maps eye (x, y, -1) to world (tx - 1, 1.5 + y, 2 - x).
      float point[4] = { (eye ? .03f : -.03f) - 1.f, 1.5f + y, 2.f - x, 1.f };
      mat4_mulVec4(view, point);
      CHECK(fabsf(point[0] - x) < 1e-5f && fabsf(point[1] - y) < 1e-5f && fabsf(point[2] + 1.f) < 1e-5f);
      mat4_mulVec4(observed, point);
      CHECK(fabsf(point[0] / point[3] - ((corner & 1) ? 1.f : -1.f)) < 1e-5f);
      CHECK(fabsf(point[1] / point[3] - ((corner >> 1) ? 1.f : -1.f)) < 1e-5f);
    }
  }
  Pass* repeated;
  CHECK(scenePass(&repeated) && repeated == pass && frameWaits == pacedFrames);
  float position[3], orientation[4], left, right, up, down;
  CHECK(viewPose(0, position, orientation) && viewAngles(1, &left, &right, &up, &down));
  uint32_t width, height; dimensions(&width, &height);
  CHECK(width == sceneWidth && height == sceneHeight && pass->width == sceneWidth && pass->height == sceneHeight && frameWaits == pacedFrames && displayTime() > 0.);
  frame->eyes[0].transform.m[0][3] = 99.f;
  mat4_identity(frame->eyes[0].pose.matrix);
  frame->eyes[0].tangents[2] = -.2f;
  CHECK(scenePass(&repeated) && repeated == pass);
  CHECK(!memcmp(vrState.scene.render.eyes, captured.eyes, sizeof(captured.eyes)));
  state.lockReady = mtx_init(&state.lock, mtx_plain) == thrd_success;
  CHECK(state.lockReady);
  state.initialized = true;
  initAllocator(&thread.stack);
  state.stream = (gpu_stream*) 1;
  state.barrier = (gpu_barrier) { 0 };
  state.limits.vertexBufferStride = 64;
  Layout builtin = { 0 }, materialLayout = { 0 };
  Sampler sampler = { 0 };
  CHECK(mtx_init(&builtin.lock, mtx_plain) == thrd_success);
  state.tick = 1;
  state.limits.uniformBufferAlign = 16;
  state.materialLayout = &materialLayout;
  state.builtinLayout = &builtin;
  state.defaultSamplers[FILTER_LINEAR] = &sampler;
  state.defaultTexture = rootTexture();
  state.features.sampleCounts = 1 | 4;
  state.defaultBuffer = lovrBufferCreate(&(BufferInfo) { .size = 16 }, NULL);
  state.defaultMaterial = lovrMaterialCreate(NULL);
  CHECK(state.defaultBuffer && state.defaultMaterial);
  ShaderSource stages[] = {
    lovrGraphicsGetDefaultShaderSource(SHADER_UNLIT, STAGE_VERTEX),
    lovrGraphicsGetDefaultShaderSource(SHADER_UNLIT, STAGE_FRAGMENT)
  };
  ShaderInfo shaderInfo = { .type = SHADER_GRAPHICS, .stages = stages, .stageCount = 2, .isDefault = true };
  Shader* shader = lovrShaderCreate(&shaderInfo);
  CHECK(shader);
  lovrPassSetShader(pass, shader);
  CHECK(lovrPassDraw(pass, &(DrawInfo) { .mode = DRAW_TRIANGLES, .vertex.format = VERTEX_EMPTY, .count = 3 }));
  CHECK(pass->cameraCount == 1 && pass->drawCount == 1 && pass->draws[0].pipelineInfo->viewCount == 2);
  Camera cameras[2];
  memcpy(cameras, pass->cameras, sizeof(cameras));
  CHECK(memcmp(cameras[0].viewMatrix, cameras[1].viewMatrix, sizeof(cameras[0].viewMatrix)));
  CHECK(memcmp(cameras[0].projection, cameras[1].projection, sizeof(cameras[0].projection)));
  renderBegins = renderEnds = recordedDraws = cameraBinds = 0;
  CHECK(lovrGraphicsSubmit(&pass, 1));
  CHECK(renderBegins == 1 && renderEnds == 1 && recordedDraws == 1 && cameraBinds == 1 && cameraOffset == 0);
  CHECK(sceneSamples > 1 ? recordedCanvas.color[0].resolve == root->renderView :
    recordedCanvas.color[0].texture == root->renderView && !recordedCanvas.color[0].resolve);
  CHECK(recordedCanvas.depth.texture == pass->target.depth.texture);
  CHECK(recordedPipeline.viewCount == 2 && recordedPipeline.multisample.count == sceneSamples && !recordedPipeline.foveated);
  CHECK(!memcmp(uploadedCameras, pass->cameras, sizeof(cameras)));
  LayerInfo panelInfo = { .width = 64, .height = 32, .filter = true, .transparent = true };
  Layer* panel = layerCreate(&panelInfo);
  CHECK(panel && layerPass(panel));
  panelCopies = panelSubmissions = 0;
  CHECK(setLayers(&panel, 1, true) && submit());
  CHECK(panelCopies == 1 && panelSubmissions == 1);
  CHECK(sceneCopies == 2 && sceneSubmissions == 2 && sceneCopiedEyes[0] == 0 && sceneCopiedEyes[1] == 1);
  CHECK(sceneHanded[0] == (uintptr_t) outputs[0]->gpu && sceneHanded[1] == (uintptr_t) outputs[1]->gpu);
  for (unsigned eye = 0; eye < 2; eye++) {
    // The overlay receives the view matrix that renders the eye, and the frustum with its downward edge in fTop.
    float renderedView[16];
    mat4_init(renderedView, captured.eyes[eye].pose.matrix);
    mat4_invert(renderedView);
    for (unsigned row = 0; row < 3; row++) {
      for (unsigned column = 0; column < 4; column++) {
        CHECK(fabsf(submittedPoses[eye].m[row][column] - renderedView[column * 4 + row]) < 1e-5f);
      }
    }
    CHECK(submittedFrusta[eye].fTop == -captured.eyes[eye].tangents[3] &&
      submittedFrusta[eye].fBottom == -captured.eyes[eye].tangents[2]);
  }
  CHECK(submittedFrusta[0].fLeft == -1.1f && submittedFrusta[1].fRight == 1.2f);
  CHECK(vrState.scene.projection.visible[0] && vrState.scene.projection.visible[1]);
  CHECK(panelVisible);
  // A steady frame keeps every overlay shown, because SteamVR would composite a hidden one's absence.
  unsigned steadyHides = runtimeHideCalls, steadyShows = runtimeShowCalls, steadyFlags = runtimeFlagCalls;
  sceneCopies = sceneSubmissions = panelCopies = panelSubmissions = 0;
  CHECK(submit() && sceneSubmissions == 2 && panelSubmissions == 1 && panelVisible);
  CHECK(runtimeHideCalls == steadyHides && runtimeShowCalls == steadyShows && runtimeFlagCalls == steadyFlags);
  // SteamVR samples a handed-off image while the next frame renders, so consecutive frames use distinct images.
  uintptr_t handed[4][2];
  for (unsigned i = 0; i < 4; i++) {
    sceneCopies = sceneSubmissions = panelCopies = panelSubmissions = 0;
    CHECK(update() && scenePass(&repeated) && repeated == pass);
    CHECK(pass->canvas.color[0].texture == root && !pass->canvas.stereo);
    CHECK(submit() && sceneCopies == 2 && sceneSubmissions == 2);
    memcpy(handed[i], sceneHanded, sizeof(handed[i]));
  }
  for (unsigned i = 0; i < 3; i++) {
    for (unsigned j = 0; j < 3; j++) CHECK((i == j) == (handed[i][0] == handed[j][0]) && handed[i][0] != handed[j][1]);
  }
  CHECK(handed[3][0] == handed[0][0] && handed[3][1] == handed[0][1]);
  // A frame drawn through lovr.headset.getTexture still reaches SteamVR, by copying each layer of the array.
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && sceneTexture(&root) && root == vrState.scene.texture && root->ref == 2);
  CHECK(!vrState.scene.prepared);
  CHECK(submit() && sceneCopies == 2 && sceneSubmissions == 2 && sceneCopiedEyes[0] == 0 && sceneCopiedEyes[1] == 1);
  CHECK(sceneCopiedOutputs[0] != sceneCopiedOutputs[1]);
  for (unsigned eye = 0; eye < 2; eye++) {
    unsigned slot = vrState.scene.outputSlot, hidden = sceneHideCalls;
    Texture* output = vrState.scene.output[slot][eye];
    output->info.usage &= ~TEXTURE_TRANSFER;
    sceneCopies = sceneSubmissions = 0;
    CHECK(!submit() && sceneCopies == eye && !sceneSubmissions && vrState.scene.outputSlot == slot);
    CHECK(sceneHideCalls == hidden + 2 && strstr(lovrGetError(), "transfer") && strstr(lovrGetError(), "rollback"));
    CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
    output->info.usage |= TEXTURE_TRANSFER;
    sceneCopies = sceneSubmissions = panelCopies = panelSubmissions = 0;
    CHECK(submit() && sceneCopies == 2 && sceneSubmissions == 2);
  }
  CHECK(setLayers(NULL, 0, true));
  unsigned handoffSlot = vrState.scene.outputSlot, handoffHides = sceneHideCalls;
  Texture** handoffOutputs = vrState.scene.output[handoffSlot];
  sceneHanded[0] = sceneHanded[1] = 0;
  failSceneHandoff = true; failSceneHandoffEye = 1; failSceneHide = true; showAttempted = true;
  sceneCopies = sceneSubmissions = 0;
  CHECK(!submit() && sceneCopies == 2 && sceneSubmissions == 2);
  CHECK(sceneHanded[0] == (uintptr_t) handoffOutputs[0]->gpu && !sceneHanded[1]);
  CHECK(vrState.scene.outputSlot == handoffSlot && sceneHideCalls == handoffHides + 2);
  CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  CHECK(strstr(lovrGetError(), "SetOverlayTexture") && strstr(lovrGetError(), "eye 1") && strstr(lovrGetError(), "HideOverlay"));
  CHECK(lovrTextureIsValid(root) && lovrPassIsValid(pass) &&
    lovrTextureIsValid(handoffOutputs[0]) && lovrTextureIsValid(handoffOutputs[1]));
  failSceneHandoff = failSceneHide = showAttempted = false;
  sceneHanded[0] = sceneHanded[1] = 0;
  sceneCopies = sceneSubmissions = 0;
  CHECK(submit() && sceneCopies == 2 && sceneSubmissions == 2);
  CHECK(sceneHanded[0] == (uintptr_t) handoffOutputs[0]->gpu && sceneHanded[1] == (uintptr_t) handoffOutputs[1]->gpu);
  CHECK(vrState.scene.outputSlot == (handoffSlot + 1) % SCENE_OUTPUTS);
  CHECK(vrState.scene.projection.visible[0] && vrState.scene.projection.visible[1]);
  // An unchanged pose is not reapplied, so the eye moves to make the transform call fail.
  vrState.scene.render.eyes[0].transform.m[0][3] += .01f;
  failSceneConfigure = true;
  CHECK(!submit() && !panelVisible && strstr(lovrGetError(), "SetOverlayTransformProjection"));
  CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  failSceneConfigure = false;
  sceneCopies = sceneSubmissions = 0;
  CHECK(setLayers(&panel, 1, true) && submit() && panelVisible);
  CHECK(setLayers(NULL, 0, true));
  failSceneHandoff = true; failSceneHandoffEye = 0; failPanelHide = true;
  sceneCopies = sceneSubmissions = 0;
  CHECK(!submit() && panelVisible && strstr(lovrGetError(), "SetOverlayTexture") && strstr(lovrGetError(), "omitted panel"));
  failPanelHide = false;
  sceneCopies = sceneSubmissions = 0;
  CHECK(!submit() && !panelVisible);
  failSceneHandoff = false;
  failSceneShow = true;
  unsigned hidesBefore = sceneHideCalls;
  sceneCopies = sceneSubmissions = 0;
  CHECK(!submit() && sceneHideCalls == hidesBefore + 2);
  CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  CHECK(lovrTextureIsValid(root) && lovrPassIsValid(pass));
  failSceneHide = true; showAttempted = false;
  sceneCopies = sceneSubmissions = 0;
  CHECK(!submit() && strstr(lovrGetError(), "ShowOverlay") && strstr(lovrGetError(), "HideOverlay"));
  CHECK(lovrTextureIsValid(root) && lovrPassIsValid(pass));
  failSceneShow = failSceneHide = showAttempted = false;
  sceneCopies = sceneSubmissions = 0;
  CHECK(submit());
  invalidTiming = true;
  CHECK(update() && !vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  CHECK(scenePass(&repeated) && !repeated && !viewPose(0, position, orientation));
  left = right = up = down = 9.f;
  CHECK(!viewAngles(0, &left, &right, &up, &down));
  CHECK(left == 0.f && right == 0.f && up == 0.f && down == 0.f);
  CHECK(displayTime() == 0. && deltaTime() == 0. && submit());
  CHECK(setLayers(&panel, 1, true) && submit() && panelVisible);
  CHECK(setLayers(NULL, 0, true) && submit() && !panelVisible);
  runtimeHideFails = true;
  CHECK(!update() && strstr(lovrGetError(), "HideOverlay"));
  runtimeHideFails = false;
  invalidTiming = false;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && repeated == pass && submit());
  CHECK(vrState.scene.projection.visible[0] && vrState.scene.projection.visible[1]);
  // Frame timing reports the backend's pacing, and the compositor's frame once the runtime offers it.
  HeadsetFrameTiming timing = { 0 };
  CHECK(frameTiming(&timing) && timing.interval == vrState.frame.stats.interval && !timing.runtime);
  CHECK(timing.work == vrState.frame.work && timing.prediction == vrState.frame.stats.prediction);
  compositorFrame = (Compositor_FrameTiming) { .m_nSize = sizeof(compositorFrame), .m_nFrameIndex = 7,
    .m_nNumFramePresents = 2, .m_nNumMisPresented = 1, .m_nNumDroppedFrames = 3, .m_nReprojectionFlags = 0x04,
    .m_flCompositorRenderGpuMs = 2.5f, .m_flCompositorRenderCpuMs = 1.25f };
  vrState.runtime.compositor = &runtimeCompositor;
  timing = (HeadsetFrameTiming) { 0 };
  CHECK(frameTiming(&timing) && timing.runtime && timing.compositor.frame == 7 && timing.compositor.presents == 2);
  CHECK(timing.compositor.mispresented == 1 && timing.compositor.dropped == 3);
  CHECK(fabs(timing.compositor.gpu - .0025) < 1e-9 && fabs(timing.compositor.cpu - .00125) < 1e-9);
  // Asynchronous reprojection being available is not reprojection; a CPU or GPU reason is.
  CHECK(!timing.compositor.reprojecting);
  compositorFrame.m_nReprojectionFlags = 0x05;
  CHECK(frameTiming(&timing) && timing.compositor.reprojecting);
  vrState.runtime.compositor = NULL;
  // Foveation needs the density map extension, which this GPU reports only once the test grants it.
  FoveationLevel level; bool dynamic; FoveationMode mode;
  state.features.foveation = false;
  state.limits.foveationTexelSize[0] = state.limits.foveationTexelSize[1] = 0;
  CHECK(!setFoveationOverlay(true) && !getFoveationOverlay() && setFoveationOverlay(false));
  gazeQueries = 0;
  CHECK(!setFoveation(FOVEATION_HIGH, true, FOVEATION_EYE_TRACKED));
  getFoveation(&level, &dynamic, &mode);
  CHECK(level == FOVEATION_NONE && !dynamic && !pass->canvas.foveation && gazeQueries == 0);
  state.features.foveation = true;
  state.limits.foveationTexelSize[0] = state.limits.foveationTexelSize[1] = 16;
  CHECK(setFoveation(FOVEATION_HIGH, true, FOVEATION_EYE_TRACKED));
  getFoveation(&level, &dynamic, &mode);
  CHECK(level == FOVEATION_HIGH && dynamic);
  CHECK(setFoveationOverlay(true) && getFoveationOverlay() && setFoveationOverlay(false) && !getFoveationOverlay());
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && repeated == pass);
  Texture* map = vrState.scene.foveation;
  CHECK(map && pass->canvas.foveation == map && !pass->canvas.stereoFoveation && !pass->canvas.stereo);
  Texture* shared;
  CHECK(foveationTexture(&shared) && shared == map);
  CHECK(pass->target.foveation == map->gpu && pass->pipeline->info.viewCount == 2 && pass->pipeline->info.foveated);
  CHECK(map->info.type == TEXTURE_ARRAY && map->info.format == FORMAT_RG8 && map->info.layers == 2 && map->ref == 2);
  CHECK(map->info.width == (sceneWidth + 15) / 16 && map->info.height == (sceneHeight + 15) / 16);
  CHECK(foveationUploads == 2 && foveationEyes[0] == 0 && foveationEyes[1] == 1 && gazeQueries == 1);
  CHECK(submit() && sceneSubmissions == 2);
  foveationUploads = 0;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && pass->canvas.foveation == map && foveationUploads == 2 && gazeQueries == 2);
  CHECK(submit());
  for (unsigned tracked = 0; tracked < 2; tracked++) {
    gazeTracked = tracked != 0;
    for (FoveationLevel requested = FOVEATION_LOW; requested <= FOVEATION_HIGH; requested++) {
      CHECK(setFoveation(requested, tracked != 0, FOVEATION_EYE_TRACKED));
      getFoveation(&level, &dynamic, &mode);
      CHECK(level == requested && dynamic == (tracked != 0));
      CHECK(setFoveationOverlay(true));
      foveationUploads = diagnosticDraws = 0;
      sceneCopies = sceneSubmissions = 0;
      CHECK(update() && scenePass(&repeated) && repeated == pass && pass->canvas.foveation == map);
      CHECK(pass->views == 2 && !pass->canvas.stereo && pass->canvas.samples == sceneSamples);
      CHECK(foveationUploads == 2 && foveationEyes[0] == 0 && foveationEyes[1] == 1);
      uint32_t target[2] = { sceneWidth, sceneHeight }, texel[2] = { 16, 16 }, size[2] = { map->info.width, map->info.height };
      size_t stride = (size_t) size[0] * size[1] * OPENVR_FOVEATION_TEXEL_BYTES;
      uint8_t* pixels = lovrImageGetLayerData(vrState.scene.foveationMap, 0, 0);
      uint8_t* expected = lovrMalloc(stride);
      for (unsigned eye = 0; eye < 2; eye++) {
        OpenVRFoveationEye view = { .gaze = { eye ? .5f : -.5f, .25f }, .tracked = gazeTracked };
        memcpy(view.tangents, vrState.scene.render.eyes[eye].tangents, sizeof(view.tangents));
        CHECK(lovrOpenVRFoveationFill(requested, &view, target, texel, size, expected));
        CHECK(!memcmp(expected, pixels + eye * stride, stride));
      }
      lovrFree(expected);
      if (tracked) CHECK(memcmp(pixels, pixels + stride, stride));
      lovrPassSetShader(pass, shader);
      CHECK(lovrPassDraw(pass, &(DrawInfo) { .mode = DRAW_TRIANGLES, .vertex.format = VERTEX_EMPTY, .count = 3 }));
      renderBegins = renderEnds = recordedDraws = cameraBinds = 0;
      CHECK(lovrGraphicsSubmit(&pass, 1));
      CHECK(renderBegins == 1 && renderEnds == 1 && recordedDraws == 1 && cameraBinds == 1 && cameraOffset == 0);
      CHECK(recordedCanvas.foveation == map->gpu && pass->draws[0].pipelineInfo->viewCount == 2);
      CHECK(pass->draws[0].pipelineInfo->foveated && pass->draws[0].pipelineInfo->multisample.count == sceneSamples);
      CHECK(submit() && sceneCopies == 2 && sceneSubmissions == 2 && diagnosticDraws == 2);
      CHECK(!uploadCount && setFoveationOverlay(false));
    }
  }
  gazeTracked = true;
  unsigned queries = gazeQueries;
  // Fixed foveation ignores the gaze, even when the runtime tracks it.
  CHECK(setFoveation(FOVEATION_HIGH, true, FOVEATION_FIXED));
  getFoveation(&level, &dynamic, &mode);
  CHECK(level == FOVEATION_HIGH && mode == FOVEATION_FIXED);
  foveationUploads = 0;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && foveationUploads == 2 && gazeQueries == queries);
  CHECK(submit());
  CHECK(setFoveation(FOVEATION_NONE, true, FOVEATION_EYE_TRACKED));
  getFoveation(&level, &dynamic, &mode);
  CHECK(level == FOVEATION_NONE && !dynamic && mode == FOVEATION_FIXED);
  foveationUploads = 0;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && !pass->canvas.foveation && !pass->canvas.stereoFoveation && !pass->target.foveation);
  CHECK(foveationTexture(&shared) && !shared);
  CHECK(foveationUploads == 0 && gazeQueries == queries && submit());
  for (unsigned failure = 0; failure < 2; failure++) {
    activeInputPose = true;
    CHECK(update() && vibrate(DEVICE_HAND_LEFT, .5f, 1.f, 120.f));
    sceneCopies = sceneSubmissions = 0;
    CHECK(scenePass(&repeated) && repeated && submit());
    unsigned hiddenBefore = sceneHideCalls;
    failActions = failure == 0; failHaptic = failure == 1;
    frameNow += .03;
    CHECK(!update() && sceneHideCalls == hiddenBefore + 2);
    CHECK(vrState.frame.updated && !vrState.frame.snapshot.head.valid && !vrState.inputSerial);
    CHECK(!vrState.scene.captured && !vrState.scene.prepared && !vrState.scene.requested);
    CHECK(!pose(DEVICE_HEAD, position, orientation) && orientation[3] == 0.f);
    CHECK(!viewPose(0, position, orientation) && !viewPose(1, position, orientation));
    CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
    runtimeHideFails = true;
    if (failure) {
      failHaptic = false; CHECK(update() && vibrate(DEVICE_HAND_LEFT, .5f, 1.f, 120.f));
      failHaptic = true; frameNow += .03;
    }
    CHECK(!update() && strstr(lovrGetError(), failure ? "deferred haptic" : "action snapshot") &&
      strstr(lovrGetError(), "HideOverlay"));
    runtimeHideFails = failActions = failHaptic = false;
    sceneCopies = sceneSubmissions = 0;
    CHECK(update() && scenePass(&repeated) && repeated && submit());
  }
  vrState.runtime.system = &runtimeSystem;
  unsigned recenterHides = sceneHideCalls;
  graphicsEvent = EVREventType_VREvent_SeatedZeroPoseReset;
  CHECK(pollEvents() && sceneHideCalls == recenterHides && vrState.frame.updated && vrState.inputSerial &&
    vrState.scene.projection.visible[0] && vrState.scene.projection.visible[1]);
  graphicsEvent = EVREventType_VREvent_StandingZeroPoseReset;
  CHECK(pollEvents() && sceneHideCalls == recenterHides + 2 && vrState.frame.updated && !vrState.frame.snapshot.head.valid);
  CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  CHECK(!viewPose(0, position, orientation) && !pose(DEVICE_HEAD, position, orientation));
  runtimeHideFails = true;
  graphicsEvent = EVREventType_VREvent_StandingZeroPoseReset;
  CHECK(!pollEvents() && strstr(lovrGetError(), "HideOverlay"));
  runtimeHideFails = false;
  vrState.events.inputFocus = true;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && repeated && submit());
  framePhotons = .1f;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && repeated && submit());
  framePhotons = .003f;
  CHECK(update() && displayTime() == 0. && deltaTime() == 0.);
  CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  CHECK(scenePass(&repeated) && !repeated && !viewPose(0, position, orientation) &&
    !viewAngles(0, &left, &right, &up, &down) && submit());
  CHECK(left == 0.f && right == 0.f && up == 0.f && down == 0.f);
  frameNow += .2;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && repeated && submit());
  CHECK(vrState.scene.projection.visible[0] && vrState.scene.projection.visible[1]);
  fatalWait = true;
  CHECK(!update() && !vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  CHECK(strstr(lovrGetError(), "frame update"));
  runtimeHideFails = true;
  CHECK(!update() && strstr(lovrGetError(), "frame update") && strstr(lovrGetError(), "HideOverlay"));
  runtimeHideFails = false;
  fatalWait = false;
  sceneCopies = sceneSubmissions = 0;
  CHECK(update() && scenePass(&repeated) && repeated && submit());
  CHECK(setLayers(NULL, 0, false) && submit());
  CHECK(!vrState.scene.projection.visible[0] && !vrState.scene.projection.visible[1]);
  CHECK(sceneSubmissions == 2);
  lovrRetain(root); lovrRetain(pass);
  TextureViewInfo viewInfo = { .type = TEXTURE_2D, .layerCount = 1, .levelCount = 1 };
  Texture* view = lovrTextureCreateView(root, &viewInfo);
  Texture* nested = lovrTextureCreateView(view, &viewInfo);
  CHECK(view && nested);
  runtimeBacking = root; runtimePass = pass;
  shutdownDrainBaseline = drainCalls;
  unsigned shutdownBaseline = shutdowns;
  runtimeHideFails = runtimeDestroyFails = true;
  CHECK(!disconnect() && connected() && !active() && shutdowns == shutdownBaseline);
  CHECK(!root->sessionDead && !pass->sessionDead && !nested->sessionDead);
  runtimeHideFails = false;
  CHECK(!disconnect() && connected() && !root->sessionDead);
  runtimeDestroyFails = false;
  CHECK(disconnect() && shutdowns == shutdownBaseline + 1 && root->sessionDead && pass->sessionDead && nested->sessionDead);
  runtimeBacking = NULL; runtimePass = NULL;
  lovrRelease(panel, layerDestroy);
  lovrRelease(nested, lovrTextureDestroy); lovrRelease(view, lovrTextureDestroy);
  lovrRelease(root, lovrTextureDestroy); lovrRelease(pass, lovrPassDestroy);
  CHECK(!sessionTextures && !sessionPasses && !deferredDestroys);
  uint32_t oldGeneration = nextGeneration;
  CHECK(connect() && start() && generation() > oldGeneration && vrState.main);
  vrState.runtime.overlay = &runtimeAPI;
  vrState.frame.updated = true;
  vrState.frame.snapshot = (OpenVRFrameSnapshot) { .origin = ETrackingUniverseOrigin_TrackingUniverseStanding,
    .width = 64, .height = 32, .head.valid = true };
  for (unsigned eye = 0; eye < 2; eye++) {
    vrState.frame.snapshot.eyes[eye] = vrState.scene.render.eyes[eye];
    vrState.frame.snapshot.eyes[eye].pose.valid = true;
    mat4_identity(vrState.frame.snapshot.eyes[eye].pose.matrix);
    vrState.frame.snapshot.eyes[eye].transform = (HmdMatrix34_t) { .m = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };
    float tangents[4] = { -1, 1, -1, 1 };
    memcpy(vrState.frame.snapshot.eyes[eye].tangents, tangents, sizeof(tangents));
  }
  CHECK(scenePass(&pass) && pass && !pass->sessionDead);
  CHECK(sceneTexture(&root) && root && !root->sessionDead);
  projectionCreates = 0;
  failProjectionCreate = 2;
  runtimeDestroyFails = true;
  CHECK(!submit() && vrState.scene.projection.eyes[0] && !vrState.scene.projection.eyes[1]);
  CHECK(!disconnect() && connected() && lovrTextureIsValid(root) && lovrPassIsValid(pass));
  runtimeDestroyFails = false;
  CHECK(disconnect() && !vrState.scene.texture && !vrState.scene.projection.eyes[0]);
  CHECK(!sessionTextures && !sessionPasses && !deferredDestroys);
  lovrRelease(shader, lovrShaderDestroy);
  for (size_t i = 0; i < COUNTOF(state.defaultShaders); i++) {
    lovrRelease(state.defaultShaders[i], lovrShaderDestroy);
    state.defaultShaders[i] = NULL;
  }
  lovrRelease(state.defaultMaterial, lovrMaterialDestroy); state.defaultMaterial = NULL;
  lovrRelease(state.defaultBuffer, lovrBufferDestroy); state.defaultBuffer = NULL;
  lovrRelease(state.defaultTexture, lovrTextureDestroy); state.defaultTexture = NULL;
  while (state.materials) {
    MaterialBlock* block = state.materials;
    state.materials = block->next;
    uint32_t available = 0;
    for (uint32_t i = block->head; i != ~0u; i = block->nodes[i].next) CHECK(++available <= MATERIAL_BLOCK_SIZE);
    CHECK(available == MATERIAL_BLOCK_SIZE);
    gpu_buffer_destroy(block->buffer);
    gpu_bundle_pool_destroy(block->bundlePool);
    lovrFree(block->buffer);
    lovrFree(block->bundlePool);
    lovrFree(block->bundles);
    lovrFree(block);
  }
  state.materialLayout = NULL;
  for (size_t i = 0; i < COUNTOF(state.bufferAllocators); i++) {
    destroyBuffers(&state.bufferAllocators[i]);
    state.bufferAllocators[i] = (BufferAllocator) { 0 };
  }
  while (state.layouts) {
    Layout* layout = state.layouts;
    state.layouts = layout->next;
    mtx_destroy(&layout->lock);
    lovrFree(layout);
  }
  mtx_destroy(&builtin.lock);
  state.builtinLayout = NULL;
  state.defaultSamplers[FILTER_LINEAR] = NULL;
  state.initialized = state.lockReady = false;
  mtx_destroy(&state.lock);
  lovrFree(thread.stack.memory);
  thread.stack = (Allocator) { 0 };
  projectionMode = traceScene = false;
  return true;
}

static bool inputCleared(void) {
  bool value = true, changed = true;
  float values[2] = { 9.f, 9.f }, p[3], q[4];
  CHECK(!down(DEVICE_HAND_LEFT, BUTTON_TRIGGER, &value, &changed) && !value && !changed);
  CHECK(!touched(DEVICE_HAND_LEFT, BUTTON_TRIGGER, &value) && !value);
  CHECK(!axis(DEVICE_HAND_LEFT, AXIS_THUMBSTICK, values) && values[0] == 0.f && values[1] == 0.f);
  CHECK(!axis(DEVICE_HAND_LEFT, AXIS_TRIGGER, values) && values[0] == 0.f);
  CHECK(!pose(DEVICE_HAND_LEFT, p, q) && q[0] == 0.f && q[3] == 0.f);
  return true;
}
static bool inputTransitions(void) {
  memset(&vrState, 0, sizeof(vrState));
  HeadsetConfig config = { .overlay = true, .origin = ORIGIN_FLOOR, .supersample = 1.f };
  CHECK(init(&config) && connect() && start());
  vrState.runtime.system = &runtimeSystem;
  vrState.runtime.overlay = &runtimeAPI;
  lovrOpenVRFrameInit(&vrState.frame, &runtimeSystem, &runtimeAPI);
  frameNow = 1.;
  activeInputPose = inputActive = inputDown = inputChanged = true;
  for (unsigned transition = 0; transition < 3; transition++) {
    inputDown = transition != 2; inputChanged = transition != 1;
    unsigned before = actionUpdates, digitalBefore = digitalReads, analogBefore = analogReads, poseBefore = poseReads;
    CHECK(update() && actionUpdates == before + 1);
    CHECK(digitalReads == digitalBefore + 4 * OPENVR_INPUT_BUTTON_COUNT &&
      analogReads == analogBefore + 2 * OPENVR_INPUT_AXIS_COUNT && poseReads == poseBefore + 4);
    inputDown = !inputDown; inputChanged = !inputChanged;
    for (unsigned repeat = 0; repeat < 3; repeat++) {
      bool value, changed;
      float values[2];
      CHECK(down(DEVICE_HAND_LEFT, BUTTON_TRIGGER, &value, &changed) && value == (transition != 2) && changed == (transition != 1));
      CHECK(touched(DEVICE_HAND_RIGHT, BUTTON_TRIGGER, &value) && value == (transition != 2));
      CHECK(axis(DEVICE_HAND_LEFT, AXIS_THUMBSTICK, values) && values[0] == .25f && values[1] == -.75f);
      CHECK(axis(DEVICE_HAND_RIGHT, AXIS_TRIGGER, values) && values[0] == .25f);
      CHECK(actionUpdates == before + 1 && digitalReads == digitalBefore + 4 * OPENVR_INPUT_BUTTON_COUNT &&
        analogReads == analogBefore + 2 * OPENVR_INPUT_AXIS_COUNT && poseReads == poseBefore + 4);
    }
  }
  {
    graphicsDashboard = true;
    CHECK(vibrate(DEVICE_HAND_LEFT, .5f, 1.f, 120.f));
    unsigned before = actionUpdates, poseBefore = poseReads;
    uint64_t serial = vrState.inputSerial;
    CHECK(pollEvents() && !focused() && !vrState.haptics.hands[0].active && vrState.inputSerial == serial);
    CHECK(!vrState.input.hands[0].buttons[0].bActive && !vrState.input.hands[0].touches[0].bActive &&
      !vrState.input.hands[0].axes[0].bActive);
    vrState.input.hands[0].buttons[0] = (InputDigitalActionData_t) { .bActive = true, .bState = true, .bChanged = true };
    vrState.input.hands[0].touches[0] = vrState.input.hands[0].buttons[0];
    vrState.input.hands[0].axes[0] = (InputAnalogActionData_t) { .bActive = true, .x = 1.f, .y = 1.f };
    for (unsigned repeat = 0; repeat < 3; repeat++) {
      bool value = true, changed = true;
      float values[2] = { 9.f, 9.f }, p[3], q[4], linear[3], angular[3];
      CHECK(pose(DEVICE_HAND_LEFT_GRIP, p, q) && q[3] == 1.f);
      CHECK(pose(DEVICE_HAND_RIGHT_POINT, p, q) && q[3] == 1.f);
      CHECK(velocity(DEVICE_HAND_LEFT, linear, angular));
      CHECK(!down(DEVICE_HAND_LEFT, BUTTON_TRIGGER, &value, &changed) && !value && !changed);
      CHECK(!touched(DEVICE_HAND_LEFT, BUTTON_TRIGGER, &value) && !value);
      CHECK(!axis(DEVICE_HAND_LEFT, AXIS_THUMBSTICK, values) && values[0] == 0.f && values[1] == 0.f);
      CHECK(!vibrate(DEVICE_HAND_LEFT, .5f, 1.f, 120.f));
      CHECK(actionUpdates == before && poseReads == poseBefore);
    }
    failHaptic = true;
    vrState.haptics.hands[0].active = true;
    CHECK(update() && actionUpdates == before + 1 && poseReads == poseBefore + 4 &&
      vrState.inputSerial == vrState.frame.snapshot.serial && !vrState.haptics.hands[0].active);
    CHECK(!vrState.input.hands[0].buttons[0].bActive && !vrState.input.hands[0].axes[0].bActive);
    float p[3], q[4];
    CHECK(pose(DEVICE_HAND_LEFT, p, q));
    CHECK(pollEvents() && pose(DEVICE_HAND_LEFT, p, q) && actionUpdates == before + 1 && poseReads == poseBefore + 4);
    failHaptic = false;
    failActions = true;
    CHECK(!update() && inputCleared());
    failActions = false;
    CHECK(update() && pose(DEVICE_HAND_LEFT, p, q));
    graphicsEvent = EVREventType_VREvent_StandingZeroPoseReset;
    CHECK(pollEvents() && inputCleared() && !vrState.frame.snapshot.head.valid);
    CHECK(update() && pose(DEVICE_HAND_LEFT, p, q));
    graphicsDashboard = false;
    CHECK(pollEvents() && focused());
    bool value, changed;
    CHECK(!down(DEVICE_HAND_LEFT, BUTTON_TRIGGER, &value, &changed));
    CHECK(update());
  }
  failActions = true;
  CHECK(!update() && inputCleared());
  double acceptedNow = vrState.frame.lastNow, acceptedEpoch = vrState.frame.epoch;
  double acceptedDisplayTime = vrState.frame.lastDisplayTime;
  CHECK(vrState.frame.updated && displayTime() == 0. && deltaTime() == 0.);
  failActions = false;
  frameNow = acceptedNow - .02;
  unsigned beforeRegression = actionUpdates;
  CHECK(update() && inputCleared() && actionUpdates == beforeRegression);
  CHECK(vrState.frame.lastNow == acceptedNow && vrState.frame.epoch == acceptedEpoch &&
    vrState.frame.lastDisplayTime == acceptedDisplayTime);
  frameNow = acceptedNow;
  CHECK(update() && actionUpdates == beforeRegression + 1 && vrState.inputSerial &&
    vrState.frame.snapshot.head.valid && vrState.frame.lastNow > acceptedNow && vrState.frame.epoch == acceptedEpoch);
  graphicsEvent = EVREventType_VREvent_StandingZeroPoseReset;
  acceptedNow = vrState.frame.lastNow; acceptedEpoch = vrState.frame.epoch;
  acceptedDisplayTime = vrState.frame.lastDisplayTime;
  CHECK(pollEvents() && inputCleared() && vrState.frame.updated);
  CHECK(vrState.frame.lastNow == acceptedNow && vrState.frame.epoch == acceptedEpoch &&
    vrState.frame.lastDisplayTime == acceptedDisplayTime);
  frameNow = acceptedNow - .02;
  beforeRegression = actionUpdates;
  CHECK(update() && inputCleared() && actionUpdates == beforeRegression && vrState.frame.lastNow == acceptedNow);
  frameNow = acceptedNow;
  vrState.events.inputFocus = true;
  CHECK(update());
  stop();
  CHECK(inputCleared() && start() && inputCleared());
  CHECK(disconnect());
  activeInputPose = inputActive = inputDown = inputChanged = false;
  return true;
}

static bool singleSampleScene(void) {
  sceneSamples = 1;
  bool ok = sceneCanvas();
  sceneSamples = 4;
  return ok;
}

static bool inputWithoutHeadsetTiming(void) {
  memset(&vrState, 0, sizeof(vrState));
  HeadsetConfig config = { .overlay = true, .origin = ORIGIN_FLOOR, .supersample = 1.f };
  CHECK(init(&config) && connect() && start());
  vrState.runtime.system = &runtimeSystem;
  vrState.runtime.overlay = &runtimeAPI;
  lovrOpenVRFrameInit(&vrState.frame, &runtimeSystem, &runtimeAPI);
  frameNow = 1.;
  activeInputPose = invalidTiming = inputActive = inputDown = inputChanged = true;
  unsigned before = actionUpdates;
  CHECK(update() && actionUpdates == before + 1);
  CHECK(vrState.inputSerial && vrState.inputSerial == vrState.frame.snapshot.serial);
  CHECK(!vrState.frame.snapshot.head.valid && !vrState.frame.snapshot.eyes[0].pose.valid &&
    !vrState.frame.snapshot.eyes[1].pose.valid);
  bool value, changed;
  float stick[2];
  CHECK(down(DEVICE_HAND_LEFT, BUTTON_TRIGGER, &value, &changed) && value && changed);
  CHECK(axis(DEVICE_HAND_RIGHT, AXIS_THUMBSTICK, stick) && stick[0] == .25f && stick[1] == -.75f);
  activeInputPose = invalidTiming = inputActive = inputDown = inputChanged = false;
  CHECK(disconnect());
  return true;
}

static bool scaledScene(void) {
  bool ok = true;
  for (unsigned samples = 1; samples <= 4 && ok; samples *= 4) {
    sceneSamples = samples;
    sceneScale = 1.5f;
    ok = sceneCanvas();
    if (ok) { sceneScale = .75f; ok = sceneCanvas(); }
  }
  sceneScale = 1.f;
  sceneSamples = 4;
  return ok;
}

int main(int argc, char** argv) {
  NativeTest tests[] = {
    { "openvr.backend.input-transitions", inputTransitions },
    { "openvr.backend.input-without-headset-timing", inputWithoutHeadsetTiming },
    { "openvr.backend.retained-graphics", retainedGraphics },
    { "openvr.backend.panel-canvas", panelCanvas },
    { "openvr.backend.scene-canvas", sceneCanvas },
    { "openvr.backend.single-sample-scene", singleSampleScene },
    { "openvr.backend.scaled-scene", scaledScene }
  };
  return nativeRunTests(argc, argv, tests, sizeof(tests) / sizeof(tests[0]));
}
