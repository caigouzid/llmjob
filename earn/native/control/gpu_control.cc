// NVIDIA GPU control for Settings: readings plus power, fan and locked-clock
// writes. NVML is opened dynamically so this addon still loads with no driver.
#include <napi.h>
#include <algorithm>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
typedef struct nvmlDevice_st *Dev;
typedef int Ret;
const Ret OK = 0;
const int TEMP_GPU = 0, CLOCK_CORE = 0, CLOCK_MEM = 2;

struct Api {
  Ret (*init)() = nullptr;
  Ret (*shutdown)() = nullptr;
  Ret (*count)(unsigned int *) = nullptr;
  Ret (*handle)(unsigned int, Dev *) = nullptr;
  Ret (*name)(Dev, char *, unsigned int) = nullptr;
  Ret (*temp)(Dev, int, unsigned int *) = nullptr;
  Ret (*fan)(Dev, unsigned int *) = nullptr;
  Ret (*fanAt)(Dev, unsigned int, unsigned int *) = nullptr;
  Ret (*fans)(Dev, unsigned int *) = nullptr;
  Ret (*power)(Dev, unsigned int *) = nullptr;
  Ret (*limit)(Dev, unsigned int *) = nullptr;
  Ret (*defaultLimit)(Dev, unsigned int *) = nullptr;
  Ret (*constraints)(Dev, unsigned int *, unsigned int *) = nullptr;
  Ret (*setLimit)(Dev, unsigned int) = nullptr;
  Ret (*clock)(Dev, int, unsigned int *) = nullptr;
  Ret (*maxClock)(Dev, int, unsigned int *) = nullptr;
  Ret (*setCore)(Dev, unsigned int, unsigned int) = nullptr;
  Ret (*resetCore)(Dev) = nullptr;
  Ret (*setMem)(Dev, unsigned int, unsigned int) = nullptr;
  Ret (*resetMem)(Dev) = nullptr;
  Ret (*setFan)(Dev, unsigned int, unsigned int) = nullptr;
  Ret (*resetFan)(Dev, unsigned int) = nullptr;
  const char *(*error)(Ret) = nullptr;
  std::string missing;
};

void *openLib() {
#ifdef _WIN32
  return (void *)LoadLibraryExA("nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
  return dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
}
void *findFn(void *lib, const char *name) {
#ifdef _WIN32
  return (void *)GetProcAddress((HMODULE)lib, name);
#else
  return dlsym(lib, name);
#endif
}

Api loadApi() {
  Api a;
  void *lib = openLib();
  if (!lib) { a.missing = "the NVIDIA management library (NVML) is not installed"; return a; }
  const char *lost = nullptr;
  auto get = [&](const char *n, bool req) { void *p = findFn(lib, n); if (!p && req && !lost) lost = n; return p; };
  a.init = (Ret (*)())get("nvmlInit_v2", true);
  a.shutdown = (Ret (*)())get("nvmlShutdown", true);
  a.count = (Ret (*)(unsigned int *))get("nvmlDeviceGetCount_v2", true);
  a.handle = (Ret (*)(unsigned int, Dev *))get("nvmlDeviceGetHandleByIndex_v2", true);
  a.error = (const char *(*)(Ret))get("nvmlErrorString", true);
  a.name = (Ret (*)(Dev, char *, unsigned int))get("nvmlDeviceGetName", false);
  a.temp = (Ret (*)(Dev, int, unsigned int *))get("nvmlDeviceGetTemperature", false);
  a.fan = (Ret (*)(Dev, unsigned int *))get("nvmlDeviceGetFanSpeed", false);
  a.fanAt = (Ret (*)(Dev, unsigned int, unsigned int *))get("nvmlDeviceGetFanSpeed_v2", false);
  a.fans = (Ret (*)(Dev, unsigned int *))get("nvmlDeviceGetNumFans", false);
  a.power = (Ret (*)(Dev, unsigned int *))get("nvmlDeviceGetPowerUsage", false);
  a.limit = (Ret (*)(Dev, unsigned int *))get("nvmlDeviceGetEnforcedPowerLimit", false);
  a.defaultLimit = (Ret (*)(Dev, unsigned int *))get("nvmlDeviceGetPowerManagementDefaultLimit", false);
  a.constraints = (Ret (*)(Dev, unsigned int *, unsigned int *))get("nvmlDeviceGetPowerManagementLimitConstraints", false);
  a.setLimit = (Ret (*)(Dev, unsigned int))get("nvmlDeviceSetPowerManagementLimit", false);
  a.clock = (Ret (*)(Dev, int, unsigned int *))get("nvmlDeviceGetClockInfo", false);
  a.maxClock = (Ret (*)(Dev, int, unsigned int *))get("nvmlDeviceGetMaxClockInfo", false);
  a.setCore = (Ret (*)(Dev, unsigned int, unsigned int))get("nvmlDeviceSetGpuLockedClocks", false);
  a.resetCore = (Ret (*)(Dev))get("nvmlDeviceResetGpuLockedClocks", false);
  a.setMem = (Ret (*)(Dev, unsigned int, unsigned int))get("nvmlDeviceSetMemoryLockedClocks", false);
  a.resetMem = (Ret (*)(Dev))get("nvmlDeviceResetMemoryLockedClocks", false);
  a.setFan = (Ret (*)(Dev, unsigned int, unsigned int))get("nvmlDeviceSetFanSpeed_v2", false);
  a.resetFan = (Ret (*)(Dev, unsigned int))get("nvmlDeviceSetDefaultFanSpeed_v2", false);
  if (lost) a.missing = std::string("this NVIDIA driver's NVML has no ") + lost;
  return a;
}
const Api &api() { static const Api a = loadApi(); return a; }

struct Failure { std::string error; Ret code = 0; };
Failure refused(const char *s) { Failure f; f.error = s; return f; }
Failure missing(const char *s) { Failure f; f.error = std::string("this NVIDIA driver does not expose ") + s; return f; }
void fail(Failure *f, const char *step, Ret r) {
  const char *said = api().error ? api().error(r) : nullptr;
  f->error = std::string(step) + ": " + (said ? said : "unknown NVML error");
  f->code = r;
}
Napi::Object answer(Napi::Env env, const Failure &f) {
  Napi::Object o = Napi::Object::New(env);
  o.Set("ok", Napi::Boolean::New(env, f.error.empty()));
  if (!f.error.empty()) { o.Set("error", f.error); o.Set("code", (double)f.code); }
  return o;
}
template <typename F>
Failure withDev(unsigned int index, const char *what, F fn) {
  Failure f;
  if (!api().missing.empty()) { f.error = api().missing; return f; }
  Ret r = api().init();
  if (r != OK) { fail(&f, "nvmlInit", r); return f; }
  Dev d = nullptr;
  r = api().handle(index, &d);
  if (r != OK) fail(&f, "no such card", r);
  else { r = fn(d); if (r != OK) fail(&f, what, r); }
  api().shutdown();
  return f;
}
int cardIndex(const Napi::CallbackInfo &info) {
  if (!info.Length() || !info[0].IsNumber()) return -1;
  double d = info[0].As<Napi::Number>().DoubleValue();
  return d >= 0 && d <= 1024 && d == (double)(int)d ? (int)d : -1;
}
int uintArg(const Napi::CallbackInfo &info, unsigned int at, int lo, int hi) {
  if (info.Length() <= at || !info[at].IsNumber()) return -1;
  double d = info[at].As<Napi::Number>().DoubleValue();
  return d >= lo && d <= hi && d == (double)(int)d ? (int)d : -1;
}
void numOrNull(Napi::Object o, const char *k, bool yes, unsigned int v, unsigned int scale) {
  if (yes) o.Set(k, Napi::Number::New(o.Env(), (double)v / scale)); else o.Set(k, o.Env().Null());
}

Napi::Value list(const Napi::CallbackInfo &info) {
  Napi::Env env = info.Env();
  Napi::Object out = Napi::Object::New(env);
  Napi::Array cards = Napi::Array::New(env, 0);
  out.Set("cards", cards);
  if (!api().missing.empty()) { out.Set("ok", false); out.Set("error", api().missing); return out; }
  Failure f;
  Ret r = api().init();
  const bool started = r == OK;
  if (!started) fail(&f, "nvmlInit", r);
  unsigned int count = 0;
  if (f.error.empty() && (r = api().count(&count)) != OK) fail(&f, "listing NVIDIA cards", r);
  if (f.error.empty()) {
    cards = Napi::Array::New(env, count);
    for (unsigned int i = 0; i < count; i++) {
      Dev d = nullptr;
      if (api().handle(i, &d) != OK) continue;
      Napi::Object c = Napi::Object::New(env);
      c.Set("index", i);
      char name[96] = {};
      c.Set("name", api().name && api().name(d, name, sizeof(name)) == OK ? name : ("GPU " + std::to_string(i)));
      unsigned int v = 0;
      numOrNull(c, "tempC", api().temp && api().temp(d, TEMP_GPU, &v) == OK, v, 1); v = 0;
      numOrNull(c, "powerW", api().power && api().power(d, &v) == OK, v, 1000); v = 0;
      numOrNull(c, "powerLimitW", api().limit && api().limit(d, &v) == OK, v, 1000); v = 0;
      numOrNull(c, "powerDefaultW", api().defaultLimit && api().defaultLimit(d, &v) == OK, v, 1000);
      unsigned int lo = 0, hi = 0;
      bool range = api().constraints && api().constraints(d, &lo, &hi) == OK;
      c.Set("powerMinW", range ? Napi::Number::New(env, (double)lo / 1000) : env.Null());
      c.Set("powerMaxW", range ? Napi::Number::New(env, (double)hi / 1000) : env.Null());
      unsigned int fanCount = 1;
      if (api().fans && api().fans(d, &fanCount) == OK) fanCount = std::max(1u, std::min(16u, fanCount));
      unsigned int sum = 0, n = 0;
      for (unsigned int fan = 0; fan < fanCount; fan++) {
        unsigned int speed = 0; bool got = false;
        if (api().fanAt) got = api().fanAt(d, fan, &speed) == OK;
        if (!got && fan == 0 && api().fan) got = api().fan(d, &speed) == OK;
        if (got) { sum += speed; n++; }
      }
      c.Set("fanPercent", n ? Napi::Number::New(env, (double)sum / n) : env.Null());
      v = 0; numOrNull(c, "coreClockMhz", api().clock && api().clock(d, CLOCK_CORE, &v) == OK, v, 1); v = 0;
      numOrNull(c, "memClockMhz", api().clock && api().clock(d, CLOCK_MEM, &v) == OK, v, 1); v = 0;
      numOrNull(c, "coreMaxClockMhz", api().maxClock && api().maxClock(d, CLOCK_CORE, &v) == OK, v, 1); v = 0;
      numOrNull(c, "memMaxClockMhz", api().maxClock && api().maxClock(d, CLOCK_MEM, &v) == OK, v, 1);
      cards.Set(i, c);
    }
  }
  if (started) api().shutdown();
  out.Set("cards", cards);
  out.Set("ok", f.error.empty());
  if (!f.error.empty()) out.Set("error", f.error);
  return out;
}

Napi::Value setPowerLimit(const Napi::CallbackInfo &info) {
  int ix = cardIndex(info), watts = uintArg(info, 1, 1, 2000);
  if (ix < 0) return answer(info.Env(), refused("the card index must be a whole number"));
  if (watts < 0) return answer(info.Env(), refused("the power limit must be a whole number of watts"));
  if (!api().setLimit) return answer(info.Env(), missing("power-limit control"));
  return answer(info.Env(), withDev(ix, "setting the power limit", [&](Dev d) { return api().setLimit(d, (unsigned int)watts * 1000); }));
}
Napi::Value resetPowerLimit(const Napi::CallbackInfo &info) {
  int ix = cardIndex(info);
  if (ix < 0) return answer(info.Env(), refused("the card index must be a whole number"));
  if (!api().setLimit || !api().defaultLimit) return answer(info.Env(), missing("power-limit control"));
  return answer(info.Env(), withDev(ix, "resetting the power limit", [&](Dev d) {
    unsigned int mw = 0; Ret r = api().defaultLimit(d, &mw); return r == OK ? api().setLimit(d, mw) : r;
  }));
}
template <typename F>
Napi::Value oneWrite(const Napi::CallbackInfo &info, const char *what, F fn) {
  int ix = cardIndex(info);
  if (ix < 0) return answer(info.Env(), refused("the card index must be a whole number"));
  return answer(info.Env(), withDev(ix, what, fn));
}
Napi::Value setCoreClock(const Napi::CallbackInfo &info) {
  int mhz = uintArg(info, 1, 1, 6000);
  if (mhz < 0) return answer(info.Env(), refused("the core clock must be a whole number of MHz"));
  if (!api().setCore) return answer(info.Env(), missing("locked core-clock control"));
  return oneWrite(info, "setting the core clock", [&](Dev d) { return api().setCore(d, mhz, mhz); });
}
Napi::Value resetCoreClock(const Napi::CallbackInfo &info) {
  if (!api().resetCore) return answer(info.Env(), missing("locked core-clock control"));
  return oneWrite(info, "resetting the core clock", [&](Dev d) { return api().resetCore(d); });
}
Napi::Value setMemoryClock(const Napi::CallbackInfo &info) {
  int mhz = uintArg(info, 1, 1, 24000);
  if (mhz < 0) return answer(info.Env(), refused("the memory clock must be a whole number of MHz"));
  if (!api().setMem) return answer(info.Env(), missing("locked memory-clock control"));
  return oneWrite(info, "setting the memory clock", [&](Dev d) { return api().setMem(d, mhz, mhz); });
}
Napi::Value resetMemoryClock(const Napi::CallbackInfo &info) {
  if (!api().resetMem) return answer(info.Env(), missing("locked memory-clock control"));
  return oneWrite(info, "resetting the memory clock", [&](Dev d) { return api().resetMem(d); });
}
template <typename F>
Napi::Value fanWrite(const Napi::CallbackInfo &info, const char *what, F fn) {
  if (!api().setFan || !api().resetFan) return answer(info.Env(), missing("fan-speed control"));
  return oneWrite(info, what, [&](Dev d) {
    unsigned int count = 1;
    if (api().fans && api().fans(d, &count) == OK) count = std::max(1u, std::min(16u, count));
    for (unsigned int fan = 0; fan < count; fan++) { Ret r = fn(d, fan); if (r != OK) return r; }
    return OK;
  });
}
Napi::Value setFanSpeed(const Napi::CallbackInfo &info) {
  int pct = uintArg(info, 1, 0, 100);
  if (pct < 0) return answer(info.Env(), refused("the fan speed must be a whole percent from 0 to 100"));
  return fanWrite(info, "setting the fan speed", [&](Dev d, unsigned int fan) { return api().setFan(d, fan, pct); });
}
Napi::Value resetFanSpeed(const Napi::CallbackInfo &info) {
  return fanWrite(info, "resetting the fan speed", [&](Dev d, unsigned int fan) { return api().resetFan(d, fan); });
}

Napi::Object initAll(Napi::Env env, Napi::Object exports) {
  exports.Set("list", Napi::Function::New(env, list));
  exports.Set("setPowerLimit", Napi::Function::New(env, setPowerLimit));
  exports.Set("resetPowerLimit", Napi::Function::New(env, resetPowerLimit));
  exports.Set("setFanSpeed", Napi::Function::New(env, setFanSpeed));
  exports.Set("resetFanSpeed", Napi::Function::New(env, resetFanSpeed));
  exports.Set("setCoreClock", Napi::Function::New(env, setCoreClock));
  exports.Set("resetCoreClock", Napi::Function::New(env, resetCoreClock));
  exports.Set("setMemoryClock", Napi::Function::New(env, setMemoryClock));
  exports.Set("resetMemoryClock", Napi::Function::New(env, resetMemoryClock));
  return exports;
}
}
NODE_API_MODULE(gpu_control, initAll)
