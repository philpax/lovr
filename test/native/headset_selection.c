#include "headset/headset_ops.h"
#include "headset/headset_openxr.h"
#include "util.h"
#include <math.h>
#include <stdlib.h>
#include "test.h"

typedef struct {
  HeadsetConfig* borrowed;
  HeadsetConfig snapshot;
  unsigned inits;
  unsigned destroys;
  unsigned connects;
  unsigned disconnects;
  unsigned starts;
  unsigned exits;
  bool connected;
  bool live;
  bool disconnectFails;
  bool startFails;
  bool initFails;
} FakeBackend;

static FakeBackend xr;
#ifdef LOVR_ENABLE_OPENVR
static FakeBackend vr;
static bool vrAvailable;
#endif
static OpenXRConnectResult ordinaryResult;
static OpenXRConnectResult overlayResult;
static bool pendingConnected;
static bool longDiagnostic;
static bool supersampleFails;
#ifdef LOVR_ENABLE_OPENVR
static bool vrSupersampleFails;
static unsigned vrSupersampleCalls, xrSupersampleCalls;
#endif
static char attempts[32];
static size_t attemptCount;
static unsigned liveCount;
static unsigned maximumLive;
static bool invalid;
static void* allocations[8];
static unsigned frees[8];
static unsigned allocationCount;

void __real_free(void* pointer);
void __wrap_free(void* pointer) {
  if (pointer) {
    for (unsigned i = 0; i < allocationCount; i++) {
      if (allocations[i] == pointer) {
        if (++frees[i] != 1) abort();
        break;
      }
    }
  }
  __real_free(pointer);
}

static char* extension(void) {
  char* pointer = lovrMalloc(32);
  strcpy(pointer, "XR_test_selection");
  if (allocationCount == 8) abort();
  allocations[allocationCount] = pointer;
  frees[allocationCount++] = 0;
  return pointer;
}

static void record(char attempt) {
  if (attemptCount + 1 >= sizeof(attempts)) abort();
  attempts[attemptCount++] = attempt;
  attempts[attemptCount] = '\0';
  invalid |= liveCount != 0;
}

static void acquire(FakeBackend* fake, bool connected) {
  invalid |= fake->live;
  fake->live = true;
  fake->connected = connected;
  liveCount++;
  if (liveCount > maximumLive) maximumLive = liveCount;
}

static bool initialize(FakeBackend* fake, HeadsetConfig* config) {
  fake->inits++;
  fake->borrowed = config;
  fake->snapshot = *config;
  if (fake->initFails) {
    lovrSetError("Backend initialization failed");
    return false;
  }
  return true;
}

static bool disconnect(FakeBackend* fake) {
  fake->disconnects++;
  if (fake->disconnectFails) return false;
  if (fake->live) liveCount--;
  fake->live = false;
  fake->connected = false;
  return true;
}

static void destroy(FakeBackend* fake) {
  invalid |= fake->live;
  fake->destroys++;
  fake->borrowed = NULL;
}

static bool start(FakeBackend* fake) {
  fake->starts++;
  return !fake->startFails;
}

static bool xrInit(HeadsetConfig* config) { return initialize(&xr, config); }
static void xrDestroy(void) { destroy(&xr); }
static bool xrDisconnect(void) { return disconnect(&xr); }
static bool xrIsConnected(void) { return xr.connected; }
static bool xrStart(void) { return start(&xr); }
static bool xrSetSupersample(float value) {
#ifdef LOVR_ENABLE_OPENVR
  xrSupersampleCalls++;
#endif
  if (supersampleFails) return lovrSetError("fake supersample failure");
  xr.snapshot.supersample = value;
  return true;
}
static bool xrResolution(const char** model, uint32_t* width, uint32_t* height) {
  *model = NULL; *width = 1800; *height = 1900; return true;
}
static uint32_t xrGeneration(void) { return xr.connected ? 1 : 0; }

OpenXRConnectResult lovrOpenXRConnect(OpenXRConnectMode mode) {
  xr.connects++;
  if (longDiagnostic) {
    char reason[1000];
    memset(reason, 'x', sizeof(reason) - 1);
    reason[sizeof(reason) - 1] = '\0';
    lovrSetError("%s", reason);
  }
  record(mode == OPENXR_CONNECT_REQUIRE_OVERLAY ? 'R' : 'X');
  OpenXRConnectResult result = mode == OPENXR_CONNECT_REQUIRE_OVERLAY ? overlayResult : ordinaryResult;
  if (result == OPENXR_CONNECT_SELECTED) acquire(&xr, true);
  if (result == OPENXR_CONNECT_CLEANUP_PENDING) acquire(&xr, pendingConnected);
  return result;
}

static bool xrConnect(void) {
  return lovrOpenXRConnect(OPENXR_CONNECT_ORDINARY) == OPENXR_CONNECT_SELECTED;
}

const HeadsetOps lovrHeadsetOpenXROps = {
  .HeadsetInit = xrInit,
  .HeadsetDestroy = xrDestroy,
  .HeadsetConnect = xrConnect,
  .HeadsetDisconnect = xrDisconnect,
  .HeadsetIsConnected = xrIsConnected,
  .HeadsetGetResolutionInfo = xrResolution,
  .HeadsetSetSupersample = xrSetSupersample,
  .HeadsetStart = xrStart,
  .HeadsetGetSessionGeneration = xrGeneration
};

#ifdef LOVR_ENABLE_OPENVR
static bool vrInit(HeadsetConfig* config) { return initialize(&vr, config); }
static void vrDestroy(void) { destroy(&vr); }
static bool vrDisconnect(void) { return disconnect(&vr); }
static bool vrIsConnected(void) { return vr.connected; }
static bool vrStart(void) { return start(&vr); }
static bool vrSetSupersample(float value) { vrSupersampleCalls++; if (vrSupersampleFails) return lovrSetError("fake openvr supersample failure"); vr.snapshot.supersample = value; return true; }
static bool vrResolution(const char** model, uint32_t* width, uint32_t* height) {
  *model = "fixture"; *width = 2000; *height = 2100; return true;
}
static void vrWillExit(void) { vr.exits++; }
static uint32_t vrGeneration(void) { return vr.connected ? 2 : 0; }
static bool vrConnect(void) {
  vr.connects++;
  record('V');
  if (vrAvailable) acquire(&vr, true);
  return vrAvailable || lovrSetError("fake openvr connect failure");
}

const HeadsetOps lovrHeadsetOpenVROps = {
  .WillExit = vrWillExit,
  .HeadsetInit = vrInit,
  .HeadsetDestroy = vrDestroy,
  .HeadsetConnect = vrConnect,
  .HeadsetDisconnect = vrDisconnect,
  .HeadsetIsConnected = vrIsConnected,
  .HeadsetGetResolutionInfo = vrResolution,
  .HeadsetSetSupersample = vrSetSupersample,
  .HeadsetStart = vrStart,
  .HeadsetGetSessionGeneration = vrGeneration
};
#endif

static void reset(void) {
  memset(&xr, 0, sizeof(xr));
#ifdef LOVR_ENABLE_OPENVR
  memset(&vr, 0, sizeof(vr));
  vrAvailable = false;
  vrSupersampleFails = false;
  vrSupersampleCalls = xrSupersampleCalls = 0;
#endif
  ordinaryResult = OPENXR_CONNECT_UNAVAILABLE_CLEANED;
  overlayResult = OPENXR_CONNECT_UNAVAILABLE_CLEANED;
  pendingConnected = longDiagnostic = supersampleFails = false;
  memset(attempts, 0, sizeof(attempts));
  attemptCount = 0;
  liveCount = 0;
  maximumLive = 0;
  invalid = false;
  allocationCount = 0;
}

static bool finish(void) {
  lovrHeadsetDestroy();
  lovrHeadsetGraphicsDestroyed();
  CHECK(liveCount == 0);
  CHECK(maximumLive <= 1);
  CHECK(!invalid);
  for (unsigned i = 0; i < allocationCount; i++) CHECK(frees[i] == 1);
  return true;
}

static bool matrix(void) {
  CHECK(HEADSET_BACKEND_OPENXR == 0);
  for (unsigned backend = 0; backend < 3; backend++) {
    for (unsigned overlay = 0; overlay < 2; overlay++) {
      for (unsigned available = 0; available < 8; available++) {
        reset();
        ordinaryResult = available & 1 ? OPENXR_CONNECT_SELECTED : OPENXR_CONNECT_UNAVAILABLE_CLEANED;
        overlayResult = available & 2 ? OPENXR_CONNECT_SELECTED : OPENXR_CONNECT_UNAVAILABLE_CLEANED;
#ifdef LOVR_ENABLE_OPENVR
        vrAvailable = (available & 4) != 0;
#endif
        HeadsetConfig config = {
          .backend = backend == 0 ? HEADSET_BACKEND_OPENXR : backend == 1 ? HEADSET_BACKEND_OPENVR : HEADSET_BACKEND_AUTO,
          .connect = true, .overlay = overlay != 0
        };
        CHECK(lovrHeadsetInit(&config));
        lovrHeadsetConnect();
        const char* expected = "";
        bool connected = false;
        if (backend == 0 || (backend == 2 && !overlay)) {
          expected = "X";
          connected = (available & 1) != 0;
        } else if (backend == 1) {
#ifdef LOVR_ENABLE_OPENVR
          expected = "V";
          connected = (available & 4) != 0;
          CHECK(vr.snapshot.overlay);
#endif
        } else if (available & 2) {
          expected = "R";
          connected = true;
        } else {
#ifdef LOVR_ENABLE_OPENVR
          expected = available & 4 ? "RV" : "RVX";
          connected = (available & 5) != 0;
#else
          expected = "RX";
          connected = (available & 1) != 0;
#endif
        }
        CHECK(strcmp(attempts, expected) == 0);
        CHECK(lovrHeadsetIsConnected() == connected);
        CHECK(lovrHeadsetGetRecenterStatus() == HEADSET_RECENTER_UNSUPPORTED);
        CHECK(!lovrHeadsetRecenter());
        #ifdef LOVR_ENABLE_OPENVR
        CHECK(lovrHeadsetRequiresPhysicalDevice() == (connected && vr.connected));
#else
        CHECK(!lovrHeadsetRequiresPhysicalDevice());
#endif
        if (connected) {
          CHECK(lovrHeadsetConnect());
          CHECK(strcmp(attempts, expected) == 0);
        }
        CHECK(lovrHeadsetPrepareGraphics());
        lovrHeadsetConnect();
        CHECK(strcmp(attempts, expected) == 0);
        CHECK(finish());
      }
    }
  }
  return true;
}

static bool legacyConnectDefault(void) {
  reset();
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  HeadsetConfig config = { .supersample = 1.f };
  CHECK(lovrHeadsetInit(&config));
  CHECK(xr.borrowed->connect);
  CHECK(lovrHeadsetConnect());
  CHECK(strcmp(attempts, "X") == 0);
  CHECK(finish());
  return true;
}

static bool connectFalse(void) {
  for (unsigned backend = 0; backend < 3; backend++) {
    reset();
    ordinaryResult = overlayResult = OPENXR_CONNECT_SELECTED;
#ifdef LOVR_ENABLE_OPENVR
    vrAvailable = true;
#endif
    HeadsetConfig config = {
      .backend = backend == 0 ? HEADSET_BACKEND_OPENXR : backend == 1 ? HEADSET_BACKEND_OPENVR : HEADSET_BACKEND_AUTO,
      .connect = false, .connectConfigured = true, .overlay = true, .supersample = 1.f
    };
    CHECK(lovrHeadsetInit(&config));
    lovrHeadsetConnect();
    CHECK(attemptCount == 0);
    CHECK(!lovrHeadsetIsConnected());
    HeadsetResolutionInfo info = { .backend = "stale", .model = "stale", .width = 1, .height = 1 };
    CHECK(lovrHeadsetGetResolutionInfo(&info));
    CHECK(!info.backend && !info.model && info.width == 0 && info.height == 0);
    supersampleFails = true;
    CHECK(!lovrHeadsetSetSupersample(1.5f));
    CHECK(strstr(lovrGetError(), "fake supersample failure"));
    CHECK(xr.inits == 1 && xr.snapshot.supersample == 1.f && xr.borrowed->supersample == 1.f);
    supersampleFails = false;
    CHECK(lovrHeadsetSetSupersample(1.5f));
    CHECK(xr.inits == 1 && xr.snapshot.supersample == 1.5f && xr.borrowed->supersample == 1.5f);
    CHECK(!lovrHeadsetConnect() && attemptCount == 0);
    CHECK(lovrHeadsetBeforeGraphicsDestroy());
    CHECK(!lovrHeadsetConnect() && attemptCount == 0);
    CHECK(xr.snapshot.supersample == 1.5f);
    CHECK(!lovrHeadsetRequiresPhysicalDevice());
    CHECK(lovrHeadsetPrepareGraphics());
    CHECK(attemptCount == 0);
    CHECK(finish());
  }
  return true;
}

static bool cleanupPending(void) {
  reset();
  longDiagnostic = true;
  HeadsetConfig diagnostic = { .backend = HEADSET_BACKEND_AUTO, .overlay = true };
  CHECK(lovrHeadsetInit(&diagnostic));
  CHECK(!lovrHeadsetConnect());
  CHECK(strstr(lovrGetError(), "[diagnostics truncated]") != NULL);
#ifdef LOVR_ENABLE_OPENVR
  CHECK(strcmp(attempts, "RVX") == 0);
#else
  CHECK(strcmp(attempts, "RX") == 0);
#endif
  CHECK(finish());
  for (unsigned connected = 0; connected < 2; connected++) {
    reset();
    overlayResult = OPENXR_CONNECT_CLEANUP_PENDING;
    pendingConnected = connected != 0;
    xr.disconnectFails = true;
    HeadsetConfig config = { .backend = HEADSET_BACKEND_AUTO, .connect = true, .overlay = true };
    CHECK(lovrHeadsetInit(&config));
    CHECK(!lovrHeadsetConnect());
    CHECK(strcmp(attempts, "R") == 0);
    CHECK(!lovrHeadsetPrepareGraphics());
    CHECK(!lovrHeadsetConnect());
    CHECK(strcmp(attempts, "R") == 0);
    CHECK(!lovrHeadsetBeforeGraphicsDestroy());
    CHECK(xr.destroys == 0);
    xr.disconnectFails = false;
    overlayResult = OPENXR_CONNECT_SELECTED;
    CHECK(lovrHeadsetConnect());
    CHECK(strcmp(attempts, "RR") == 0);
    CHECK(lovrHeadsetIsConnected());
    CHECK(lovrHeadsetPrepareGraphics());
    CHECK(finish());
  }
  return true;
}

static bool freeze(void) {
  reset();
  HeadsetConfig desktop = { .backend = HEADSET_BACKEND_AUTO, .connect = true, .overlay = true };
  CHECK(lovrHeadsetInit(&desktop));
  const float invalidValues[] = { 0.f, -0.f, -1.f, INFINITY, -INFINITY, NAN };
  for (size_t i = 0; i < COUNTOF(invalidValues); i++) {
    CHECK(!lovrHeadsetSetSupersample(invalidValues[i]));
    CHECK(strstr(lovrGetError(), "finite and positive") != NULL);
    CHECK(xr.snapshot.supersample == desktop.supersample && xr.borrowed->supersample == desktop.supersample);
  }
  CHECK(lovrHeadsetSetSupersample(1.5f));
  CHECK(xr.snapshot.supersample == 1.5f && xr.borrowed->supersample == 1.5f);
  CHECK(lovrHeadsetPrepareGraphics());
  CHECK(!lovrHeadsetSetSupersample(2.f));
  CHECK(strstr(lovrGetError(), "before graphics") != NULL);
  CHECK(xr.snapshot.supersample == 1.5f && xr.borrowed->supersample == 1.5f);
  overlayResult = ordinaryResult = OPENXR_CONNECT_SELECTED;
#ifdef LOVR_ENABLE_OPENVR
  vrAvailable = true;
#endif
  CHECK(!lovrHeadsetConnect());
  CHECK(attemptCount == 0);
  CHECK(finish());

  reset();
  overlayResult = OPENXR_CONNECT_SELECTED;
#ifdef LOVR_ENABLE_OPENVR
  vrAvailable = true;
#endif
  HeadsetConfig config = { .backend = HEADSET_BACKEND_AUTO, .connect = true, .overlay = true };
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetPrepareGraphics());
  xr.startFails = true;
  CHECK(!lovrHeadsetStart());
  CHECK(strcmp(attempts, "R") == 0);
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  overlayResult = ordinaryResult = OPENXR_CONNECT_UNAVAILABLE_CLEANED;
  lovrHeadsetConnect();
  CHECK(strchr(attempts, 'V') == NULL);
  CHECK(strchr(attempts, 'X') == NULL);
  CHECK(finish());

  reset();
  overlayResult = OPENXR_CONNECT_SELECTED;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetPrepareGraphics());
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  overlayResult = ordinaryResult = OPENXR_CONNECT_UNAVAILABLE_CLEANED;
#ifdef LOVR_ENABLE_OPENVR
  vrAvailable = true;
#endif
  lovrHeadsetConnect();
  CHECK(strchr(attempts, 'V') == NULL);
  CHECK(strchr(attempts, 'X') == NULL);
  CHECK(finish());
  return true;
}

static bool actualExit(void) {
  reset();
  lovrHeadsetWillExit();
  CHECK(xr.exits == 0);
  HeadsetConfig config = { .backend = HEADSET_BACKEND_OPENXR, .connect = true };
  CHECK(lovrHeadsetInit(&config));
  lovrHeadsetWillExit();
  CHECK(xr.exits == 0);
  CHECK(finish());
#ifdef LOVR_ENABLE_OPENVR
  reset();
  config.backend = HEADSET_BACKEND_OPENVR;
  vrAvailable = true;
  CHECK(lovrHeadsetInit(&config));
  lovrHeadsetWillExit();
  CHECK(vr.exits == 0);
  CHECK(lovrHeadsetConnect());
  CHECK(vr.exits == 0);
  lovrHeadsetWillExit();
  CHECK(vr.exits == 1);
  lovrHeadsetWillExit();
  CHECK(vr.exits == 2);
  CHECK(finish());
  lovrHeadsetWillExit();
  CHECK(vr.exits == 2);
#endif
  return true;
}

static bool ownership(void) {
  reset();
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  HeadsetConfig first = {
    .backend = HEADSET_BACKEND_OPENXR, .connect = true, .supersample = 1.25f,
    .overlayOrder = 17, .extensionCount = 1, .extensions = extension()
  };
  char* originalExtensions = first.extensions;
  CHECK(lovrHeadsetInit(&first));
  CHECK(xr.borrowed != &first);
  CHECK(xr.snapshot.extensions == originalExtensions);
  CHECK(frees[0] == 0);
  first.supersample = 8.f;
  first.overlayOrder = 99;
  HeadsetConfig second = {
    .backend = HEADSET_BACKEND_AUTO, .connect = false, .connectConfigured = true, .overlay = true,
    .extensionCount = 1, .extensions = extension()
  };
  CHECK(lovrHeadsetInit(&second));
  CHECK(frees[1] == 1);
  CHECK(frees[0] == 0);
  CHECK(xr.inits == 1);
  CHECK(xr.borrowed->supersample == 1.25f);
  CHECK(xr.borrowed->overlayOrder == 17);
  CHECK(xr.borrowed->extensions == originalExtensions);
  CHECK(strcmp(xr.borrowed->extensions, "XR_test_selection") == 0);
  CHECK(lovrHeadsetConnect());
  CHECK(strcmp(attempts, "X") == 0);
  lovrHeadsetDestroy();
  CHECK(xr.destroys == 0);
  CHECK(frees[0] == 0);
  CHECK(lovrHeadsetIsConnected());
  xr.disconnectFails = true;
  lovrHeadsetDestroy();
  CHECK(xr.destroys == 0);
  CHECK(frees[0] == 0);
  CHECK(xr.borrowed->extensions == originalExtensions);
  CHECK(lovrHeadsetIsConnected());
  xr.disconnectFails = false;
  CHECK(finish());
  CHECK(xr.destroys == 1);
  CHECK(frees[0] == 1);
  lovrHeadsetDestroy();
  CHECK(xr.destroys == 1);
  CHECK(frees[0] == 1);
  return true;
}

static bool gpuLifetime(void) {
  reset();
  CHECK(lovrHeadsetPrepareGraphics());
  HeadsetConfig first = { .supersample = 1.f };
  HeadsetConfig second = { .supersample = 2.f };
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  CHECK(lovrHeadsetInit(&first));
  CHECK(!lovrHeadsetConnect());
  CHECK(attemptCount == 0);
  lovrHeadsetDestroy();
  CHECK(lovrHeadsetInit(&second));
  CHECK(!lovrHeadsetConnect());
  CHECK(attemptCount == 0);
  xr.disconnectFails = true;
  CHECK(!lovrHeadsetBeforeGraphicsDestroy());
  CHECK(!lovrHeadsetConnect());
  CHECK(attemptCount == 0);
  xr.disconnectFails = false;
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  CHECK(!lovrHeadsetConnect());
  CHECK(attemptCount == 0);
  lovrHeadsetGraphicsDestroyed();
  CHECK(lovrHeadsetConnect());
  CHECK(strcmp(attempts, "X") == 0);
  CHECK(xr.borrowed->supersample == 2.f);
  CHECK(lovrHeadsetPrepareGraphics());
  CHECK(finish());
  return true;
}

static bool deferredAcquire(void) {
  reset();
  HeadsetConfig first = { .supersample = 1.f, .extensionCount = 1, .extensions = extension() };
  HeadsetConfig rejected = { .supersample = 2.f, .extensionCount = 1, .extensions = extension() };
  HeadsetConfig fresh = { .supersample = 3.f, .extensionCount = 1, .extensions = extension() };
  CHECK(lovrHeadsetInit(&first));
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  CHECK(lovrHeadsetConnect());
  xr.disconnectFails = true;
  lovrHeadsetDestroy();
  CHECK(!lovrHeadsetInit(&rejected));
  CHECK(strstr(lovrGetError(), "cleanup") != NULL);
  CHECK(frees[0] == 0 && frees[1] == 1 && xr.inits == 1 && xr.destroys == 0);
  CHECK(xr.borrowed->supersample == 1.f);
  xr.disconnectFails = false;
  CHECK(lovrHeadsetInit(&fresh));
  CHECK(xr.inits == 2 && xr.destroys == 1 && frees[0] == 1);
  CHECK(xr.borrowed->supersample == 3.f && xr.borrowed->extensions == fresh.extensions);
  CHECK(finish());
  CHECK(xr.destroys == 2);
  lovrHeadsetDestroy();
  CHECK(xr.destroys == 2);
  return true;
}

static bool failedInitAcquire(void) {
  for (unsigned retained = 0; retained < 2; retained++) {
    reset();
    HeadsetConfig first = { .supersample = 1.f, .extensionCount = 1, .extensions = extension() };
    HeadsetConfig rejected = { .supersample = 2.f, .extensionCount = 1, .extensions = extension() };
    HeadsetConfig fresh = { .supersample = 3.f, .extensionCount = 1, .extensions = extension() };
    xr.initFails = true;
    xr.disconnectFails = retained;
    CHECK(!lovrHeadsetInit(&first));
    CHECK(frees[0] == !retained && xr.destroys == !retained);
    if (retained) {
      CHECK(!lovrHeadsetInit(&rejected));
      CHECK(strstr(lovrGetError(), "cleanup") != NULL);
    } else {
      lovrFree(rejected.extensions);
    }
    xr.initFails = xr.disconnectFails = false;
    CHECK(lovrHeadsetInit(&fresh));
    CHECK(xr.inits == 2 && xr.destroys == 1 && frees[0] == 1);
    CHECK(xr.borrowed->supersample == 3.f);
    CHECK(finish());
    CHECK(xr.destroys == 2);
  }
  return true;
}

static bool resolutionPolicy(void) {
  reset();
  CHECK(!lovrHeadsetSetSupersample(1.5f));
  CHECK(strstr(lovrGetError(), "before graphics"));
  CHECK(xr.inits == 0 && xr.snapshot.supersample == 0.f);
  HeadsetConfig config = { .backend = HEADSET_BACKEND_OPENXR, .connect = true, .supersample = 1.f };
  CHECK(lovrHeadsetInit(&config));
  HeadsetResolutionInfo info;
  CHECK(lovrHeadsetGetResolutionInfo(&info));
  CHECK(!info.backend && !info.model && !info.width && !info.height);
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetGetResolutionInfo(&info));
  CHECK(!strcmp(info.backend, "openxr") && !info.model && info.width == 1800 && info.height == 1900);
  CHECK(lovrHeadsetSetSupersample(1.5f));
  CHECK(xr.snapshot.supersample == 1.5f && xr.borrowed->supersample == 1.5f);
  CHECK(!lovrHeadsetSetSupersample(0.f));
  CHECK(xr.snapshot.supersample == 1.5f);
  CHECK(lovrHeadsetPrepareGraphics());
  CHECK(!lovrHeadsetSetSupersample(2.f));
  CHECK(finish());
  reset();
  config.backend = HEADSET_BACKEND_OPENXR;
  config.supersample = 1.75f;
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(xr.snapshot.supersample == 1.75f);
  supersampleFails = true;
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  CHECK(lovrHeadsetConnect());
  CHECK(xr.snapshot.supersample == 1.75f && xr.borrowed->supersample == 1.75f);
  CHECK(finish());
  config.supersample = 1.f;
#ifdef LOVR_ENABLE_OPENVR
  reset();
  config.backend = HEADSET_BACKEND_OPENVR;
  vrAvailable = true;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetGetResolutionInfo(&info));
  CHECK(!strcmp(info.backend, "openvr") && !strcmp(info.model, "fixture"));
  CHECK(info.width == 2000 && info.height == 2100);
  CHECK(lovrHeadsetSetSupersample(1.25f));
  CHECK(vr.snapshot.supersample == 1.25f && xr.snapshot.supersample == 1.f);
  CHECK(vr.borrowed->supersample == 1.25f && xr.borrowed->supersample == 1.25f);
  CHECK(vrSupersampleCalls == 1 && xrSupersampleCalls == 0);
  supersampleFails = true;
  vrSupersampleFails = true;
  CHECK(!lovrHeadsetSetSupersample(2.f));
  CHECK(strstr(lovrGetError(), "fake openvr supersample failure"));
  CHECK(vr.snapshot.supersample == 1.25f && xr.snapshot.supersample == 1.f);
  CHECK(vr.borrowed->supersample == 1.25f && xr.borrowed->supersample == 1.25f);
  CHECK(vrSupersampleCalls == 2 && xrSupersampleCalls == 0);
  vrSupersampleFails = false;
  CHECK(lovrHeadsetSetSupersample(1.f));
  CHECK(vr.snapshot.supersample == 1.f && xr.snapshot.supersample == 1.f);
  CHECK(lovrHeadsetSetSupersample(1.5f));
  supersampleFails = true;
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  CHECK(lovrHeadsetConnect());
  CHECK(vr.snapshot.supersample == 1.5f && xr.snapshot.supersample == 1.f);
  CHECK(finish());
  reset();
  config.backend = HEADSET_BACKEND_OPENVR;
  vrAvailable = true;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetSetSupersample(1.5f));
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  vrAvailable = false;
  CHECK(!lovrHeadsetConnect());
  CHECK(strstr(lovrGetError(), "fake openvr connect failure"));
  CHECK(xr.snapshot.supersample == 1.5f && xrSupersampleCalls == 1);
  CHECK(lovrHeadsetPrepareGraphics());
  CHECK(finish());

  reset();
  config.backend = HEADSET_BACKEND_OPENVR;
  vrAvailable = true;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetSetSupersample(1.5f));
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  vrAvailable = false;
  supersampleFails = true;
  CHECK(!lovrHeadsetConnect());
  CHECK(strstr(lovrGetError(), "fake openvr connect failure"));
  CHECK(strstr(lovrGetError(), "fake supersample failure"));
  CHECK(xr.snapshot.supersample == 1.f);
  CHECK(!lovrHeadsetPrepareGraphics());
  CHECK(!lovrHeadsetSetSupersample(2.f));
  CHECK(strstr(lovrGetError(), "simulator policy is pending"));
  CHECK(xr.snapshot.supersample == 1.f && xr.borrowed->supersample == 1.5f);
  supersampleFails = false;
  CHECK(!lovrHeadsetConnect());
  CHECK(strstr(lovrGetError(), "fake openvr connect failure"));
  CHECK(xr.snapshot.supersample == 1.5f);
  CHECK(lovrHeadsetPrepareGraphics());
  CHECK(finish());
  reset();
  config.backend = HEADSET_BACKEND_OPENVR;
  vrAvailable = true;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetSetSupersample(1.5f));
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  vrAvailable = false;
  vr.disconnectFails = true;
  CHECK(!lovrHeadsetConnect());
  CHECK(strstr(lovrGetError(), "fake openvr connect failure"));
  CHECK(xrSupersampleCalls == 0 && !lovrHeadsetPrepareGraphics());
  vr.disconnectFails = false;
  CHECK(!lovrHeadsetConnect());
  CHECK(strstr(lovrGetError(), "fake openvr connect failure"));
  CHECK(xr.snapshot.supersample == 1.5f && xrSupersampleCalls == 1);
  CHECK(lovrHeadsetPrepareGraphics());
  CHECK(finish());
  reset();
  config.backend = HEADSET_BACKEND_AUTO;
  config.overlay = true;
  vrAvailable = false;
  overlayResult = OPENXR_CONNECT_UNAVAILABLE_CLEANED;
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(vr.inits == 1 && !vr.connected && xr.connected);
  vrSupersampleFails = true;
  CHECK(lovrHeadsetSetSupersample(1.5f));
  CHECK(vrSupersampleCalls == 0 && xrSupersampleCalls == 1);
  CHECK(xr.snapshot.supersample == 1.5f && vr.snapshot.supersample == 1.f);
  supersampleFails = true;
  CHECK(!lovrHeadsetSetSupersample(2.f));
  CHECK(strstr(lovrGetError(), "fake supersample failure"));
  CHECK(xr.snapshot.supersample == 1.5f && vr.snapshot.supersample == 1.f);
  CHECK(xr.borrowed->supersample == 1.5f && vr.borrowed->supersample == 1.5f);
  CHECK(finish());

  reset();
  config.backend = HEADSET_BACKEND_AUTO;
  config.overlay = true;
  config.supersample = 1.75f;
  vrAvailable = true;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(vr.snapshot.supersample == 1.75f);
  vrAvailable = false;
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  supersampleFails = true;
  vrSupersampleFails = true;
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  CHECK(lovrHeadsetConnect());
  CHECK(xr.snapshot.supersample == 1.75f && vr.snapshot.supersample == 1.75f);
  CHECK(xrSupersampleCalls == 0 && vrSupersampleCalls == 0);
  CHECK(finish());
  config.supersample = 1.f;

  reset();
  config.backend = HEADSET_BACKEND_AUTO;
  config.overlay = true;
  vrAvailable = true;
  CHECK(lovrHeadsetInit(&config));
  CHECK(lovrHeadsetConnect());
  CHECK(lovrHeadsetSetSupersample(1.5f));
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  vrAvailable = false;
  ordinaryResult = OPENXR_CONNECT_SELECTED;
  CHECK(lovrHeadsetConnect());
  CHECK(xr.snapshot.supersample == 1.5f && xrSupersampleCalls == 2);
  CHECK(vr.snapshot.supersample == 1.5f && vrSupersampleCalls == 1);
  CHECK(lovrHeadsetBeforeGraphicsDestroy());
  vrAvailable = true;
  ordinaryResult = OPENXR_CONNECT_UNAVAILABLE_CLEANED;
  vrSupersampleFails = true;
  vr.disconnectFails = true;
  CHECK(!lovrHeadsetConnect());
  CHECK(strstr(lovrGetError(), "fake openvr supersample failure"));
  CHECK(vr.connected && !lovrHeadsetPrepareGraphics());
  CHECK(vr.snapshot.supersample == 1.5f && xr.snapshot.supersample == 1.5f);
  vr.disconnectFails = false;
  vrSupersampleFails = false;
  CHECK(lovrHeadsetConnect());
  CHECK(vr.connected && vr.snapshot.supersample == 1.5f);
  CHECK(finish());
#endif
  return true;
}

int main(int argc, char** argv) {
  const NativeTest tests[] = {
    { "selection.resolution-policy", resolutionPolicy },
    { "selection.matrix", matrix },
    { "selection.connect-false", connectFalse },
    { "selection.legacy-connect-default", legacyConnectDefault },
    { "selection.cleanup-pending", cleanupPending },
    { "selection.freeze", freeze },
    { "selection.gpu-lifetime", gpuLifetime },
    { "selection.ownership", ownership },
    { "selection.deferred-acquire", deferredAcquire },
    { "selection.failed-init-acquire", failedInitAcquire },
    { "selection.actual-exit", actualExit }
  };
  return nativeRunTests(argc, argv, tests, COUNTOF(tests));
}
