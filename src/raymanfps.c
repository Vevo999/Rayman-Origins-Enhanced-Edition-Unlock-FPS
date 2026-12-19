// RaymanFPS - proxy version.dll para Rayman Origins: Enhanced Edition (x64)
// Faz o loop de logica (fixo em 60 Hz) rodar na taxa alvo, com dt = 1/alvo,
// mantendo 1 tick de logica por quadro (1:1) e a velocidade do jogo em tempo real.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

/* ---------------- proxy de version.dll ---------------- */
#define EXPORTS(X) \
  X(GetFileVersionInfoA) X(GetFileVersionInfoByHandle) X(GetFileVersionInfoExA) \
  X(GetFileVersionInfoExW) X(GetFileVersionInfoSizeA) X(GetFileVersionInfoSizeExA) \
  X(GetFileVersionInfoSizeExW) X(GetFileVersionInfoSizeW) X(GetFileVersionInfoW) \
  X(VerFindFileA) X(VerFindFileW) X(VerInstallFileA) X(VerInstallFileW) \
  X(VerLanguageNameA) X(VerLanguageNameW) X(VerQueryValueA) X(VerQueryValueW)

#define DECL_PTR(n) void *p_##n = NULL;
EXPORTS(DECL_PTR)

#define STUB(n) __asm__(".globl " #n "\n" #n ":\n jmp *p_" #n "(%rip)\n");
EXPORTS(STUB)

static HMODULE g_real;
static int g_logJump;
static float g_jumpScaleCfg, g_jumpAutoMul = 1.0f;
static int g_animDiag;
static int g_precise;
static int g_noTrail;
static int g_hits = 1;
static int g_dumpFields;
static int g_fix60 = 1;
static int g_liveDbg;
static int g_smoothAnim = 1;
static int g_nrules;
static int g_vsyncOffCfg, g_vrrMargin = 0, g_autoTarget;
static float g_vrrPct = 5.0f;
static float hz_to_target(float raw);
static void load_rules(const wchar_t *ini);
static void hook_float_reader(void *ser);
static int g_pLim = 1, g_pDt = 1, g_pDt2 = 1;
static wchar_t g_dir[MAX_PATH];

static void load_real(void) {
  wchar_t path[MAX_PATH];
  UINT n = GetSystemDirectoryW(path, MAX_PATH);
  wcscpy(path + n, L"\\version.dll");
  g_real = LoadLibraryW(path);
  if (!g_real) return;
#define RESOLVE(n) p_##n = (void *)GetProcAddress(g_real, #n);
  EXPORTS(RESOLVE)
}

/* ---------------- log / config ---------------- */
static void logf_(const char *fmt, ...) {
  wchar_t p[MAX_PATH];
  _snwprintf(p, MAX_PATH, L"%sRaymanFPS.log", g_dir);
  FILE *f = _wfopen(p, L"a");
  if (!f) return;
  SYSTEMTIME st; GetLocalTime(&st);
  fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
  va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
  fputc('\n', f); fclose(f);
}

static wchar_t g_extra[MAX_PATH * 4];

// Carrega DLLs extras (ex.: ReShade64.dll) fora do loader lock, antes do jogo criar o dispositivo grafico.
static DWORD WINAPI load_extra(LPVOID unused) {
  (void)unused;
  wchar_t *ctx = NULL;
  for (wchar_t *t = wcstok_s(g_extra, L";,", &ctx); t; t = wcstok_s(NULL, L";,", &ctx)) {
    while (*t == L' ') t++;
    if (!*t) continue;
    wchar_t p[MAX_PATH];
    if (wcschr(t, L':')) wcsncpy(p, t, MAX_PATH); else _snwprintf(p, MAX_PATH, L"%s%s", g_dir, t);
    p[MAX_PATH - 1] = 0;
    HMODULE h = LoadLibraryW(p);
    logf_("LoadDLLs: %ls -> %s (erro %lu)", p, h ? "carregada" : "FALHOU", h ? 0UL : GetLastError());
  }
  return 0;
}

/* Taxa de atualizacao do monitor principal. Usa QueryDisplayConfig (valor exato, ex.: 239.96)
 * e cai para EnumDisplaySettings se falhar. */
/* taxa exata do monitor cujo nome GDI e' "dev" (ex.: \\.\DISPLAY1); NULL = principal */
static float detect_hz_dev(const wchar_t *dev) {
  UINT32 np = 0, nm = 0;
  if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) == ERROR_SUCCESS && np && np < 64) {
    DISPLAYCONFIG_PATH_INFO paths[64]; DISPLAYCONFIG_MODE_INFO modes[128];
    if (nm > 128) nm = 128;
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths, &nm, modes, NULL) == ERROR_SUCCESS) {
      for (UINT32 i = 0; i < np; i++) {
        int match = 0;
        if (dev) {
          DISPLAYCONFIG_SOURCE_DEVICE_NAME sn; memset(&sn, 0, sizeof sn);
          sn.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME; sn.header.size = sizeof sn;
          sn.header.adapterId = paths[i].sourceInfo.adapterId; sn.header.id = paths[i].sourceInfo.id;
          if (DisplayConfigGetDeviceInfo(&sn.header) == ERROR_SUCCESS && !_wcsicmp(sn.viewGdiDeviceName, dev)) match = 1;
        } else {
          UINT32 si = paths[i].sourceInfo.modeInfoIdx;
          if (si < nm && modes[si].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE &&
              modes[si].sourceMode.position.x == 0 && modes[si].sourceMode.position.y == 0) match = 1;
        }
        if (match) {
          DISPLAYCONFIG_RATIONAL r = paths[i].targetInfo.refreshRate;
          if (r.Denominator && r.Numerator) return (float)((double)r.Numerator / r.Denominator);
        }
      }
    }
  }
  DEVMODEW dm; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
  if (EnumDisplaySettingsW(dev, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
    return (float)dm.dmDisplayFrequency;
  return 60.f;
}
static float detect_hz(void) { return detect_hz_dev(NULL); }

/* Hz do monitor -> FPS alvo. Com V-Sync desligado (VRR) fica VRRCapPercent % abaixo
 * (padrao 5 %: 240 -> 228, 165 -> 156, 144 -> 136), o que mantem qualquer monitor
 * G-Sync/FreeSync dentro da faixa do VRR. VRRCapMargin > 0 tira mais N quadros fixos. */
static float hz_to_target(float raw) {
  float hz = raw;
  if (g_vsyncOffCfg) {
    if (g_vrrPct > 0.f) hz = raw * (1.0f - g_vrrPct / 100.0f);
    hz = (float)(int)hz;                    // arredonda para baixo: nunca passa do teto do VRR
    if (g_vrrMargin > 0) hz -= (float)g_vrrMargin;
  } else hz = (float)(int)(raw + 0.5f);     // com V-Sync: igual ao monitor
  if (hz < 30.f) hz = 30.f;
  if (hz > 1000.f) hz = 1000.f;
  return hz;
}

static float pick_target(void) {
  wchar_t ini[MAX_PATH];
  _snwprintf(ini, MAX_PATH, L"%sRaymanFPS.ini", g_dir);
  if (GetFileAttributesW(ini) == INVALID_FILE_ATTRIBUTES) {
    FILE *f = _wfopen(ini, L"w");
    if (f) {
      fputs("[Settings]\n"
            "; Taxa de quadros alvo. 0 = usar a taxa de atualizacao atual do monitor.\n"
            "; Use o mesmo valor do seu monitor (ex.: 144, 160, 165, 240) e deixe o V-Sync ligado.\n"
            "TargetFPS=0\n"
            "; 1 = liga o mod, 0 = desliga (jogo volta aos 60 originais)\n"
            "Enabled=1\n"
            "; API grafica: auto, d3d12 ou vulkan (ajuda a escolher a API certa no instalador do ReShade)\n"
            "GraphicsAPI=auto\n"
            "; DLLs extras para carregar junto (separe com ;), ex.: ReShade64.dll\n"
            "LoadDLLs=\n", f);
      fclose(f);
    }
  }
  wchar_t api[32];
  GetPrivateProfileStringW(L"Settings", L"GraphicsAPI", L"auto", api, 32, ini);
  if (!_wcsicmp(api, L"d3d12") || !_wcsicmp(api, L"direct3d12")) SetEnvironmentVariableW(L"SDL_GPU_DRIVER", L"direct3d12");
  else if (!_wcsicmp(api, L"vulkan")) SetEnvironmentVariableW(L"SDL_GPU_DRIVER", L"vulkan");
  if (_wcsicmp(api, L"auto")) logf_("GraphicsAPI=%ls", api);
  GetPrivateProfileStringW(L"Settings", L"LoadDLLs", L"", g_extra, MAX_PATH * 4, ini);
  g_pLim = GetPrivateProfileIntW(L"Debug", L"PatchLimiter", 1, ini);
  g_pDt = GetPrivateProfileIntW(L"Debug", L"PatchDt", 1, ini);
  g_pDt2 = GetPrivateProfileIntW(L"Debug", L"PatchDt2", 1, ini);
  { wchar_t b[32]; GetPrivateProfileStringW(L"Settings", L"JumpFix", L"auto", b, 32, ini);
    if (!_wcsnicmp(b, L"auto", 4)) { g_jumpScaleCfg = -1.0f; if (b[4] == L':') g_jumpAutoMul = (float)_wtof(b + 5); }
    else g_jumpScaleCfg = (float)_wtof(b); }
  g_animDiag = GetPrivateProfileIntW(L"Debug", L"AnimDiag", 0, ini);
  g_precise = GetPrivateProfileIntW(L"Settings", L"PreciseLimiter", 1, ini);
  g_noTrail = GetPrivateProfileIntW(L"Settings", L"DisableTrail", 0, ini);
  g_hits = GetPrivateProfileIntW(L"Settings", L"JumpFixHits", 1, ini);
  g_dumpFields = GetPrivateProfileIntW(L"Debug", L"DumpFields", 0, ini);
  g_fix60 = GetPrivateProfileIntW(L"Settings", L"Fix60", 1, ini);
  g_liveDbg = GetPrivateProfileIntW(L"Debug", L"LiveDebug", 0, ini);
  g_smoothAnim = GetPrivateProfileIntW(L"Settings", L"SmoothAnim", 1, ini);
  g_vsyncOffCfg = !GetPrivateProfileIntW(L"Settings", L"VSync", 1, ini);
  g_vrrMargin = GetPrivateProfileIntW(L"Settings", L"VRRCapMargin", 0, ini);
  { wchar_t b[32]; GetPrivateProfileStringW(L"Settings", L"VRRCapPercent", L"5", b, 32, ini); g_vrrPct = (float)_wtof(b); }
  load_rules(ini);
  if (!g_pLim || !g_pDt || !g_pDt2) logf_("Debug: PatchLimiter=%d PatchDt=%d PatchDt2=%d", g_pLim, g_pDt, g_pDt2);
  if (!GetPrivateProfileIntW(L"Settings", L"Enabled", 1, ini)) return 0.f;
  int t = GetPrivateProfileIntW(L"Settings", L"TargetFPS", 0, ini);
  float hz = (float)t;
  if (t <= 0) {
    float raw = detect_hz();
    g_autoTarget = 1;
    hz = hz_to_target(raw);
    logf_("TargetFPS=0: monitor principal = %.3f Hz, usando %.0f FPS", raw, hz);
  }
  if (hz < 30.f) hz = 30.f;
  if (hz > 1000.f) hz = 1000.f;
  return hz;
}

/* ---------------- busca de padroes ---------------- */
static BYTE *find(BYTE *b, SIZE_T n, const char *pat, const char *mask) {
  SIZE_T m = strlen(mask);
  for (SIZE_T i = 0; i + m <= n; i++) {
    SIZE_T j = 0;
    for (; j < m; j++) if (mask[j] == 'x' && b[i + j] != (BYTE)pat[j]) break;
    if (j == m) return b + i;
  }
  return NULL;
}

static float *g_fps, *g_fps2, *g_dt2, *g_dt;
static float g_target;


static void write_f(float *p, float v) {
  DWORD old;
  if (*p == v) return;
  if (VirtualProtect(p, 4, PAGE_READWRITE, &old)) {
    *p = v;
    VirtualProtect(p, 4, old, &old);
  }
}

static int apply(void) {
  int changed = 0;
  float dt = 1.0f / g_target;
  if (g_pLim && *g_fps != g_target) { write_f(g_fps, g_target); changed = 1; }
  if (g_pDt && *g_dt != dt) { write_f(g_dt, dt); changed = 1; }
  if (g_pLim && g_fps2 && *g_fps2 != g_target) { write_f(g_fps2, g_target); changed = 1; }
  if (g_pDt2 && g_dt2 && *g_dt2 != dt) { write_f(g_dt2, dt); changed = 1; }
  return changed;
}

static void log_gfx(void) {
  static const wchar_t *mods[] = {L"d3d12.dll", L"dxgi.dll", L"vulkan-1.dll", L"d3d11.dll", L"d3d9.dll", L"opengl32.dll", L"ReShade64.dll"};
  char buf[256] = ""; 
  for (unsigned k = 0; k < sizeof mods / sizeof *mods; k++)
    if (GetModuleHandleW(mods[k])) { char t[40]; _snprintf(t, sizeof t, "%ls ", mods[k]); strncat(buf, t, sizeof buf - strlen(buf) - 1); }
  logf_("modulos graficos carregados: %s", buf[0] ? buf : "(nenhum)");
}


/* ---------------- diagnostico da animacao ----------------
 * Funcao de atualizacao do player de animacao (RVA 0x171820): tempo += dt * playRate.
 * Interceptada pela vtable (RVA 0xa72080) so para medir o dt que o jogo passa.
 */
typedef void (*animupd_fn)(void *, float);
static animupd_fn g_origAnim;
static volatile LONG g_anCnt; static float g_anMin = 1e9f, g_anMax, g_anRateMax; static double g_anSum;
static void *g_anCaller[8]; static LONG g_anCallerN[8];
static SRWLOCK g_anLock = SRWLOCK_INIT;
static void anim_hook(void *self, float dt) {
  void *ra = __builtin_return_address(0);
  AcquireSRWLockExclusive(&g_anLock);
  g_anCnt++; g_anSum += dt; if (dt < g_anMin) g_anMin = dt; if (dt > g_anMax) g_anMax = dt;
  float rate = *(float *)((BYTE *)self + 0xd0); if (rate > g_anRateMax) g_anRateMax = rate;
  for (int i = 0; i < 8; i++) { if (g_anCaller[i] == ra) { g_anCallerN[i]++; break; } if (!g_anCaller[i]) { g_anCaller[i] = ra; g_anCallerN[i] = 1; break; } }
  ReleaseSRWLockExclusive(&g_anLock);
  g_origAnim(self, dt);
}
static void anim_report(void) {
  static int n; if (!g_origAnim || n >= 30) return;
  AcquireSRWLockExclusive(&g_anLock);
  if (g_anCnt) {
    n++;
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    char cs[512]; int o = 0;
    for (int i = 0; i < 8 && g_anCaller[i]; i++) o += _snprintf(cs + o, sizeof(cs) - o, " %llx:%ld", (unsigned long long)((BYTE *)g_anCaller[i] - base), g_anCallerN[i]);
    logf_("anim: %ld chamadas, dt medio %.6f min %.6f max %.6f (1/dt medio %.1f), playRate max %.2f, chamadores%s",
          g_anCnt, g_anSum / g_anCnt, g_anMin, g_anMax, g_anCnt / g_anSum, g_anRateMax, cs);
  }
  g_anCnt = 0; g_anSum = 0; g_anMin = 1e9f; g_anMax = 0; g_anRateMax = 0;
  memset(g_anCaller, 0, sizeof g_anCaller); memset(g_anCallerN, 0, sizeof g_anCallerN);
  ReleaseSRWLockExclusive(&g_anLock);
}
static void install_anim_diag(BYTE *base) {
  static const BYTE pro[] = {0x40,0x53,0x48,0x83,0xEC,0x30,0x0F,0x29,0x74,0x24,0x20};
  void **slot = (void **)(base + 0xa72080);
  BYTE *fn = base + 0x171820;
  if (IsBadReadPtr(slot, 8) || *slot != fn || memcmp(fn, pro, sizeof pro)) { logf_("anim: diagnostico nao instalado (versao diferente)"); return; }
  DWORD old;
  if (VirtualProtect(slot, 8, PAGE_READWRITE, &old)) { g_origAnim = (animupd_fn)*slot; *slot = (void *)anim_hook; VirtualProtect(slot, 8, old, &old); logf_("anim: diagnostico instalado"); }
}


/* ---------------- depuracao ao vivo: quem le as constantes de tempo ----------------
 * Ao apertar F9 no jogo, por 15 s, breakpoints de hardware (sem depurador externo) marcam cada
 * instrucao que le 1/60, 60.0, 30.0 ou o contador de quadros. No fim, grava no log os pontos
 * do codigo mais frequentes. Ativado com [Debug] LiveDebug=1.
 */
#include <tlhelp32.h>

static ULONG_PTR g_wAddr[4];
static const char *g_wName[4] = {"1/60", "60.0", "30.0", "contador"};
#define WH 4096
static struct { ULONG_PTR rip; LONG n; LONG dr; } g_wTab[WH];
static volatile LONG g_wSpin, g_wOn, g_wLost;
static void w_record(int k, ULONG_PTR rip) {
  unsigned h = (unsigned)((rip * 2654435761u) ^ k) % WH;
  while (InterlockedExchange(&g_wSpin, 1)) YieldProcessor();
  for (int t = 0; t < WH; t++, h = (h + 1) % WH) {
    if (g_wTab[h].rip == rip && g_wTab[h].dr == k) { g_wTab[h].n++; break; }
    if (!g_wTab[h].rip) { g_wTab[h].rip = rip; g_wTab[h].dr = k; g_wTab[h].n = 1; break; }
    if (t == WH - 1) g_wLost++;
  }
  InterlockedExchange(&g_wSpin, 0);
}
static LONG CALLBACK w_veh(EXCEPTION_POINTERS *e) {
  if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
  CONTEXT *c = e->ContextRecord;
  DWORD64 st = c->Dr6 & 0xF;
  if (!st || !g_wOn) return EXCEPTION_CONTINUE_SEARCH;
  for (int k = 0; k < 4; k++) if (st & (1ull << k)) w_record(k, (ULONG_PTR)c->Rip);
  c->Dr6 = 0;
  return EXCEPTION_CONTINUE_EXECUTION;
}
static void w_setall(int on) {
  DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
  HANDLE sn = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (sn == INVALID_HANDLE_VALUE) return;
  THREADENTRY32 te; te.dwSize = sizeof te;
  int n = 0;
  for (BOOL ok = Thread32First(sn, &te); ok; ok = Thread32Next(sn, &te)) {
    if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
    HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
    if (!th) continue;
    if (SuspendThread(th) != (DWORD)-1) {
      CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
      if (GetThreadContext(th, &c)) {
        if (on) {
          c.Dr0 = g_wAddr[0]; c.Dr1 = g_wAddr[1]; c.Dr2 = g_wAddr[2]; c.Dr3 = g_wAddr[3];
          DWORD64 d7 = 0;
          for (int k = 0; k < 4; k++) if (g_wAddr[k]) d7 |= (1ull << (2 * k)) | (3ull << (16 + 4 * k)) | (3ull << (18 + 4 * k));
          c.Dr7 = d7;
        } else { c.Dr0 = c.Dr1 = c.Dr2 = c.Dr3 = 0; c.Dr7 = 0; }
        c.Dr6 = 0;
        if (SetThreadContext(th, &c)) n++;
      }
      ResumeThread(th);
    }
    CloseHandle(th);
  }
  CloseHandle(sn);
  logf_("depuracao: breakpoints %s em %d threads", on ? "ligados" : "desligados", n);
}
static int w_cmp(const void *a, const void *b) { return ((const LONG *)b)[2] - ((const LONG *)a)[2]; }
static void w_report(void) {
  BYTE *base = (BYTE *)GetModuleHandleW(NULL);
  static struct { ULONG_PTR rip; LONG dr; LONG n; } arr[WH];
  int m = 0;
  for (int i = 0; i < WH; i++) if (g_wTab[i].rip) { arr[m].rip = g_wTab[i].rip; arr[m].dr = g_wTab[i].dr; arr[m].n = g_wTab[i].n; m++; }
  qsort(arr, m, sizeof arr[0], w_cmp);
  logf_("depuracao: %d pontos distintos (perdidos %ld). Contagem em 15 s:", m, g_wLost);
  for (int i = 0; i < m && i < 150; i++) {
    ULONG_PTR r = arr[i].rip;
    long long rva = (long long)(r - (ULONG_PTR)base);
    logf_("  %-8s rva %llx  %ld x", g_wName[arr[i].dr], rva, arr[i].n);
  }
  memset(g_wTab, 0, sizeof g_wTab); g_wLost = 0;
}
static void w_poll(void) {
  static int state; static ULONGLONG t0; static PVOID veh;
  if (!g_liveDbg) return;
  if (state == 0 && (GetAsyncKeyState(VK_F9) & 0x8000)) {
    BYTE *base = (BYTE *)GetModuleHandleW(NULL);
    g_wAddr[0] = (ULONG_PTR)(base + 0xa6fb90); g_wAddr[1] = (ULONG_PTR)(base + 0xa6e108);
    g_wAddr[2] = (ULONG_PTR)(base + 0xa834e8); g_wAddr[3] = (ULONG_PTR)((BYTE *)g_fps + 0x14);
    if (!veh) veh = AddVectoredExceptionHandler(1, w_veh);
    g_wOn = 1; w_setall(1); t0 = GetTickCount64(); state = 1;
    logf_("depuracao: captura iniciada (F9)");
    MessageBeep(MB_OK);
  } else if (state == 1 && GetTickCount64() - t0 > 15000) {
    w_setall(0); g_wOn = 0; w_report(); state = 2; t0 = GetTickCount64();
    MessageBeep(MB_ICONASTERISK);
  } else if (state == 2 && GetTickCount64() - t0 > 3000) state = 0;
}

static DWORD WINAPI watcher(LPVOID unused) {
  (void)unused;
  int logged = 0;
  // O jogo tem uma funcao propria que volta o limite para 60 (ex.: ao aplicar opcoes).
  // Reaplica sempre que isso acontecer, durante toda a sessao.
  for (unsigned i = 0;; i++) {
    if (apply() && logged < 20) { logged++; logf_("jogo voltou o limite para 60, reaplicado (%.1f s)", i / 1000.0); }
    if (i == 15000) log_gfx();
    if (i % 20 == 0) w_poll();
    // mede a taxa real do loop do jogo pelo contador de quadros (fps + 0x14)
    if (i % 5000 == 0) {
      static unsigned last; static ULONGLONG lt; static int nlog;
      unsigned cur = *(volatile unsigned *)((BYTE *)g_fps + 0x14);
      ULONGLONG now = GetTickCount64();
      if (lt && nlog < 40 && now > lt) { nlog++; logf_("medido: %.1f quadros/s de logica", (cur - last) * 1000.0 / (double)(now - lt)); }
      last = cur; lt = now;
      anim_report();
    }
    Sleep(1);
  }
  return 0;
}


/* ---------------- correcao do pulo ----------------
 * O pulo aplica controllerJumpForceY (e os impulsos X) como forca em UM tick: impulso = F * dt.
 * Com dt menor o impulso encolhe e o Rayman nao sai do chao. Multiplicamos esses campos do
 * template do controlador do jogador por (alvo/60) logo depois que o jogo os carrega.
 */
typedef void *(*serialize_fn)(void *, void *, void *, void *);
static serialize_fn g_origSer;
static float g_jumpScale = 1.0f;
static const unsigned g_jumpFields[] = {
  0x15c,                                   // controllerWalkMiniJumpForce
  0x250,                                   // controllerJumpForceY (indice 1, usado no log)
  0x260, 0x26c, 0x278, 0x284, 0x290, 0x29c, 0x2a8, 0x2b4, // controllerJumpImpulseX*
  0x6a0,                                   // wallSlideJumpImpulseX (pulo de parede)
  0x484, 0x488, 0x48c, 0x490,              // controllerClimbEdge{Swing,SwingReduced,Punch,Move}Impulse
  0x578,                                   // controllerSwingJumpForceX
  // forcas de golpe recebido / quique (impulsos de um tick)
  0x4ac, 0x4b0, 0x4b4, 0x4c4, 0x4c8, 0x4cc, 0x4dc, 0x4e0, 0x4e4,
  0x4e8, 0x4ec, 0x4f0, 0x4f4, 0x4f8, 0x4fc,
  0x5d8, 0x63c, 0x640, 0x644,              // crushHitDownForce, reducedSizeHit*Force
};
#define NJF_CORE 16   // os 16 primeiros sao pulo/impulsos; o resto so com JumpFixHits=1
#define NJF (sizeof g_jumpFields / sizeof *g_jumpFields)
#define MAXT 64
static struct { BYTE *tpl; float scaled[NJF]; } g_tpls[MAXT];
static int g_ntpl;
static SRWLOCK g_lock = SRWLOCK_INIT;

static void *ser_hook(void *self, void *ser, void *a3, void *a4) {
  if (g_dumpFields || g_nrules) hook_float_reader(ser);
  void *r = g_origSer(self, ser, a3, a4);
  BYTE *t = (BYTE *)self;
  AcquireSRWLockExclusive(&g_lock);
  int k;
  for (k = 0; k < g_ntpl && g_tpls[k].tpl != t; k++);
  if (k == g_ntpl) { if (g_ntpl < MAXT) { g_tpls[k].tpl = t; for (unsigned j = 0; j < NJF; j++) g_tpls[k].scaled[j] = -1e30f; g_ntpl++; } else k = -1; }
  if (k >= 0) {
    for (unsigned j = 0; j < (g_hits ? NJF : NJF_CORE); j++) {
      float *f = (float *)(t + g_jumpFields[j]);
      if (*f != g_tpls[k].scaled[j]) {           // valor recem-carregado (original)
        float v = *f * g_jumpScale;
        if (j == 1 && g_logJump < 8) { g_logJump++; logf_("pulo: template %p controllerJumpForceY %.3f -> %.3f", t, *f, v); }
        *f = v; g_tpls[k].scaled[j] = v;
      }
    }
  }
  if (g_noTrail) memset(t + 0x920, 0, 0x40);   // tinyTrail{Sprint,Wallrun,WallrunJump,Normal}Color = transparente
  ReleaseSRWLockExclusive(&g_lock);
  return r;
}

static void install_jump_fix(BYTE *base, IMAGE_NT_HEADERS *nt) {
  IMAGE_SECTION_HEADER *s0 = IMAGE_FIRST_SECTION(nt);
  // 1) acha a string "controllerJumpForceY"
  BYTE *str = NULL;
  for (int i = 0; i < nt->FileHeader.NumberOfSections && !str; i++) {
    IMAGE_SECTION_HEADER *s = s0 + i;
    if (s->Characteristics & IMAGE_SCN_MEM_EXECUTE || s->Misc.VirtualSize > 64u << 20) continue;
    BYTE *p = find(base + s->VirtualAddress, s->Misc.VirtualSize, "\0controllerJumpForceY\0", "xxxxxxxxxxxxxxxxxxxxxx");
    if (p) str = p + 1;
  }
  if (!str) { logf_("pulo: string nao encontrada"); return; }
  // 2) acha o lea rdx,[rip+X] que aponta para ela e volta ate o inicio da funcao (padding CC)
  BYTE *fn = NULL;
  for (int i = 0; i < nt->FileHeader.NumberOfSections && !fn; i++) {
    IMAGE_SECTION_HEADER *s = s0 + i;
    if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize > 64u << 20) continue;
    BYTE *b = base + s->VirtualAddress; SIZE_T n = s->Misc.VirtualSize;
    for (SIZE_T j = 0; j + 7 <= n; j++) {
      if (b[j] == 0x48 && b[j + 1] == 0x8D && b[j + 2] == 0x15 && b + j + 7 + *(INT32 *)(b + j + 3) == str) {
        BYTE *q = b + j;
        for (int lim = 0; lim < 0x4000 && !(q[-1] == 0xCC && q[-2] == 0xCC); lim++) q--;
        fn = q; break;
      }
    }
  }
  if (!fn) { logf_("pulo: funcao de leitura do template nao encontrada"); return; }
  // 3) acha o slot da vtable que aponta para essa funcao
  for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
    IMAGE_SECTION_HEADER *s = s0 + i;
    if (s->Characteristics & IMAGE_SCN_MEM_EXECUTE || s->Misc.VirtualSize > 64u << 20) continue;
    BYTE *b = base + s->VirtualAddress; SIZE_T n = s->Misc.VirtualSize & ~(SIZE_T)7;
    for (SIZE_T j = 0; j < n; j += 8) {
      if (*(BYTE **)(b + j) == fn) {
        void **slot = (void **)(b + j); DWORD old;
        g_origSer = (serialize_fn)fn;
        if (VirtualProtect(slot, 8, PAGE_READWRITE, &old)) {
          *slot = (void *)ser_hook; VirtualProtect(slot, 8, old, &old);
          logf_("pulo: correcao instalada (escala %.3f, funcao %p, vtable %p)", g_jumpScale, fn, slot);
        }
        return;
      }
    }
  }
  logf_("pulo: vtable nao encontrada");
}

/* ---------------- gancho generico no leitor de campos float ----------------
 * O leitor de dados do jogo chama ser->vtbl[0x98/8](ser, "nomeDoCampo", &campo, ...) para cada float.
 * Interceptando essa chamada vemos (e podemos ajustar) qualquer campo de qualquer componente,
 * inclusive dos que ficam na parte protegida do exe.
 */
typedef void *(*serf_fn)(void *, const char *, float *, void *);
static serf_fn g_origF;
#define MAXRULE 160
static struct { char name[64]; int op; float k; } g_rules[MAXRULE];  // op 1 = escala por (alvo/60)*k, 2 = potencia 60/alvo, 3 = fator de suavizacao 1-(1-v)^(60/alvo)

#define MAXSEEN 4096
static unsigned g_seenHash[MAXSEEN]; static int g_nseen;

static unsigned hstr(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (BYTE)*s++) * 16777619u; return h; }

static void dump_field(const char *name, float v) {
  unsigned h = hstr(name);
  for (int i = 0; i < g_nseen; i++) if (g_seenHash[i] == h) return;
  if (g_nseen >= MAXSEEN) return;
  g_seenHash[g_nseen++] = h;
  wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%sRaymanFPS_campos.log", g_dir);
  FILE *f = _wfopen(p, L"a"); if (!f) return;
  fprintf(f, "%s = %g\n", name, v); fclose(f);
}

static void *serf_hook(void *ser, const char *name, float *field, void *a4) {
  void *r = g_origF(ser, name, field, a4);
  if (!name || !field || IsBadReadPtr(name, 1)) return r;
  if (g_dumpFields) dump_field(name, *field);
  for (int i = 0; i < g_nrules; i++) {
    if (strcmp(name, g_rules[i].name)) continue;
    float v = *field, nv = v;
    if (g_rules[i].op == 1) nv = v * (g_target / 60.0f) * g_rules[i].k;
    else if (g_rules[i].op == 2 && v > 0.0f) nv = powf(v, 60.0f / g_target * g_rules[i].k);
    else if (g_rules[i].op == 3 && v > 0.0f && v < 1.0f) nv = 1.0f - powf(1.0f - v, 60.0f / g_target);
    else if (g_rules[i].op == 4) nv = v * g_rules[i].k;
    else if (g_rules[i].op == 5) { static int nw; if (nw < 300) { nw++; logf_("ver %s = %g (chamador rva %llx)", name, v,
        (unsigned long long)((BYTE *)__builtin_return_address(0) - (BYTE *)GetModuleHandleW(NULL))); } break; }
    *field = nv;
    { static LONG hits[MAXRULE]; if (hits[i] < 3) { hits[i]++; logf_("regra %s: %.6f -> %.6f (chamador rva %llx)", name, v, nv,
        (unsigned long long)((BYTE *)__builtin_return_address(0) - (BYTE *)GetModuleHandleW(NULL))); } }
    break;
  }
  return r;
}


/* leitor de Vec2 (slot 0x78): mesmo esquema, regras aplicadas nos dois componentes */
static serf_fn g_origV;
static void *serv_hook(void *ser, const char *name, float *v, void *a4) {
  void *r = g_origV(ser, name, v, a4);
  if (!name || !v || IsBadReadPtr(name, 1)) return r;
  if (g_dumpFields) {
    char nm[80]; _snprintf(nm, sizeof nm, "%s(vec2 y=%g)", name, v[1]); dump_field(nm, v[0]);
  }
  for (int i = 0; i < g_nrules; i++) {
    if (strcmp(name, g_rules[i].name)) continue;
    float x = v[0], y = v[1], k = 1.0f;
    if (g_rules[i].op == 1) k = (g_target / 60.0f) * g_rules[i].k;
    else if (g_rules[i].op == 4) k = g_rules[i].k;
    v[0] = x * k; v[1] = y * k;
    { static LONG hits[MAXRULE]; if (hits[i] < 3) { hits[i]++; logf_("regra %s: (%.3f, %.3f) -> (%.3f, %.3f) (chamador rva %llx)", name, x, y, v[0], v[1],
        (unsigned long long)((BYTE *)__builtin_return_address(0) - (BYTE *)GetModuleHandleW(NULL))); } }
    break;
  }
  return r;
}

static void hook_float_reader(void *ser) {
  static volatile LONG done;
  if (done || InterlockedExchange(&done, 1)) return;
  void **vt = *(void ***)ser;
  void **slot = &vt[0x98 / 8];
  DWORD old;
  if (VirtualProtect(slot, 8, PAGE_READWRITE, &old)) {
    g_origF = (serf_fn)*slot; *slot = (void *)serf_hook; VirtualProtect(slot, 8, old, &old);
    void **slotV = &vt[0x78 / 8]; DWORD o2;
    if (VirtualProtect(slotV, 8, PAGE_READWRITE, &o2)) { g_origV = (serf_fn)*slotV; *slotV = (void *)serv_hook; VirtualProtect(slotV, 8, o2, &o2); }
    logf_("leitor de campos interceptado (vtable %p, regras %d, dump %d)", vt, g_nrules, g_dumpFields);
  }
}

static void load_rules(const wchar_t *ini) {
  // [Fields] nome=scale | scale:K | pow | lerp
  static wchar_t buf[32768];
  DWORD n = GetPrivateProfileSectionW(L"Fields", buf, 32768, ini);
  for (wchar_t *p = buf; n && *p && g_nrules < MAXRULE; p += wcslen(p) + 1) {
    wchar_t *eq = wcschr(p, L'='); if (!eq || *p == L';') continue;
    *eq = 0; wchar_t *val = eq + 1;
    WideCharToMultiByte(CP_ACP, 0, p, -1, g_rules[g_nrules].name, 64, NULL, NULL);
    if (!_wcsnicmp(val, L"pow", 3)) { g_rules[g_nrules].op = 2; g_rules[g_nrules].k = val[3] == L':' ? (float)_wtof(val + 4) : 1.0f; }
    else if (!_wcsnicmp(val, L"lerp", 4)) g_rules[g_nrules].op = 3;
    else if (!_wcsnicmp(val, L"watch", 5)) g_rules[g_nrules].op = 5;
    else if (!_wcsnicmp(val, L"mul:", 4)) { g_rules[g_nrules].op = 4; g_rules[g_nrules].k = (float)_wtof(val + 4); }
    else if (!_wcsnicmp(val, L"scale", 5)) { g_rules[g_nrules].op = 1; g_rules[g_nrules].k = val[5] == L':' ? (float)_wtof(val + 6) : 1.0f; }
    else continue;
    g_nrules++;
  }
}

/* ---------------- V-Sync desligado (para G-Sync / FreeSync) ----------------
 * O jogo usa Direct3D 9. Interceptamos Direct3DCreate9 na tabela de importacao do exe e,
 * em CreateDevice/Reset, trocamos PresentationInterval por IMMEDIATE (sem V-Sync).
 */
#include <d3d9.h>
static int g_vsyncOff;
typedef IDirect3D9 *(WINAPI *pD3DCreate9)(UINT);
static pD3DCreate9 g_origCreate9;
typedef HRESULT (STDMETHODCALLTYPE *pCreateDevice)(IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **);
static pCreateDevice g_origCreateDevice;
typedef HRESULT (STDMETHODCALLTYPE *pReset)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);
static pReset g_origReset;

static void fix_pp(D3DPRESENT_PARAMETERS *pp, const char *who) {
  if (!pp) return;
  static int n;
  if (n++ < 6) logf_("%s: janela=%s %ux%u intervalo original=0x%lx -> sem V-Sync", who, pp->Windowed ? "sim" : "tela cheia",
                     pp->BackBufferWidth, pp->BackBufferHeight, (unsigned long)pp->PresentationInterval);
  pp->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
}

static void patch_slot(void **slot, void *fn, void **orig) {
  DWORD old;
  if (*slot == fn) return;
  if (VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old)) { *orig = *slot; *slot = fn; VirtualProtect(slot, sizeof(void *), old, &old); }
}

static HRESULT STDMETHODCALLTYPE hReset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *pp) {
  fix_pp(pp, "Reset");
  return g_origReset(dev, pp);
}

static void retarget_for_window(HWND w, D3DPRESENT_PARAMETERS *pp) {
  if (!g_autoTarget || !g_fps) return;
  float raw = 0.f;
  if (pp && !pp->Windowed && pp->FullScreen_RefreshRateInHz > 1) raw = (float)pp->FullScreen_RefreshRateInHz;
  if (raw <= 0.f) {
    HWND hw = w ? w : (pp ? pp->hDeviceWindow : NULL);
    HMONITOR mon = hw ? MonitorFromWindow(hw, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi; memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi;
    if (mon && GetMonitorInfoW(mon, (MONITORINFO *)&mi)) raw = detect_hz_dev(mi.szDevice);
  }
  if (raw <= 0.f) return;
  float t = hz_to_target(raw);
  if (t == g_target) return;
  logf_("monitor do jogo: %.3f Hz -> alvo ajustado de %.0f para %.0f FPS", raw, g_target, t);
  float oldT = g_target;
  g_target = t;
  apply();
  if (g_jumpScaleCfg < 0.0f && g_pDt) g_jumpScale = g_jumpScale * (t / oldT);
}

static HRESULT STDMETHODCALLTYPE hCreateDevice(IDirect3D9 *d3d, UINT a, D3DDEVTYPE t, HWND w, DWORD f, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out) {
  retarget_for_window(w, pp);
  fix_pp(pp, "CreateDevice");
  HRESULT hr = g_origCreateDevice(d3d, a, t, w, f, pp, out);
  if (SUCCEEDED(hr) && out && *out && !g_origReset) {
    void **vt = *(void ***)*out;
    patch_slot(&vt[16], (void *)hReset, (void **)&g_origReset);
  }
  return hr;
}

static IDirect3D9 *WINAPI hCreate9(UINT sdk) {
  IDirect3D9 *d = g_origCreate9(sdk);
  if (d && !g_origCreateDevice) {
    void **vt = *(void ***)d;
    patch_slot(&vt[16], (void *)hCreateDevice, (void **)&g_origCreateDevice);
  }
  return d;
}

static void install_vsync_off(BYTE *base, IMAGE_NT_HEADERS *nt) {
  IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (!dir.VirtualAddress) return;
  for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); d->Name; d++) {
    if (_stricmp((char *)(base + d->Name), "d3d9.dll")) continue;
    IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
    IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
    for (; names->u1.AddressOfData; names++, iat++) {
      if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
      IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
      if (!strcmp((char *)ibn->Name, "Direct3DCreate9")) {
        patch_slot((void **)&iat->u1.Function, (void *)hCreate9, (void **)&g_origCreate9);
        logf_("V-Sync: Direct3DCreate9 interceptado (VSync=0)");
        return;
      }
    }
  }
  logf_("V-Sync: importacao de Direct3DCreate9 nao encontrada");
}


/* ---------------- constantes 60.0 usadas como "por segundo" ----------------
 * Alguns pontos do jogo calculam velocidade como (posicao - posicao_anterior) * 60, ou contam
 * janelas de 60 quadros. Trocamos a referencia a constante 60.0 pela variavel de FPS do jogo
 * (que o mod mantem no alvo), assim o resultado fica certo em qualquer taxa.
 */
static void fix_60_consts(BYTE *base) {
  static const unsigned rvas[] = { 0x59aa6e, 0x59aa76, 0x59adf8, 0x59ae00, 0x32c760 };
  BYTE *c60 = base + 0xa6e108;
  int ok = 0;
  if (IsBadReadPtr(c60, 4) || *(float *)c60 != 60.0f) { logf_("60fix: constante nao encontrada"); return; }
  for (unsigned i = 0; i < sizeof rvas / sizeof *rvas; i++) {
    BYTE *ins = base + rvas[i];
    if (ins[0] != 0xF3 || ins[1] != 0x0F) continue;
    INT32 *d = (INT32 *)(ins + 4);
    if (ins + 8 + *d != c60) continue;
    INT32 nd = (INT32)((BYTE *)g_fps - (ins + 8));
    DWORD old;
    if (VirtualProtect(d, 4, PAGE_EXECUTE_READWRITE, &old)) { *d = nd; VirtualProtect(d, 4, old, &old); ok++; }
  }
  FlushInstructionCache(GetCurrentProcess(), NULL, 0);
  logf_("60fix: %d de 5 pontos ajustados para o FPS alvo", ok);
}


/* ---------------- animacao suave ----------------
 * O amostrador de animacao faz quadro = tempo / (1/60) e, se o template nao pedir o contrario,
 * arredonda para o quadro inteiro. Resultado: a pose so muda 60 vezes por segundo, mesmo com o
 * jogo a 237. Trocando o desvio condicional por um salto incondicional a pose usa o quadro
 * fracionario (interpolado), entao a animacao acompanha o FPS.
 */

static void fix_anim_round(BYTE *base) {
  static const BYTE pat[] = {0x83,0xB8,0xAC,0x02,0x00,0x00,0x00,0x75,0x09,0xF3,0x0F,0x58,0xC6};
  BYTE *p = base + 0x1407ca;
  if (IsBadReadPtr(p, sizeof pat) || memcmp(p, pat, sizeof pat)) { logf_("anim suave: padrao nao encontrado"); return; }
  DWORD old;
  if (VirtualProtect(p + 7, 1, PAGE_EXECUTE_READWRITE, &old)) { p[7] = 0xEB; VirtualProtect(p + 7, 1, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 16); logf_("anim suave: ativada (pose interpolada a cada quadro)"); }
}


/* ---------------- limitador preciso (frame pacing) ----------------
 * O loop do jogo espera o proximo quadro com Sleep(1) em laco. Sleep(1) dorme de 1 a 2 ms
 * (ate 15 ms sem timeBeginPeriod), o que gera tremida no tempo dos quadros. Trocamos essa
 * chamada por uma espera curta de alta resolucao (~0,2 ms), como RivaTuner/Special K fazem,
 * e o quadro sai praticamente no tempo exato.
 */
static HANDLE g_hrTimer;
static void WINAPI precise_sleep(DWORD ms) {
  (void)ms;
  if (g_hrTimer) {
    LARGE_INTEGER due; due.QuadPart = -2000;   // 0,2 ms (unidades de 100 ns, relativo)
    if (SetWaitableTimer(g_hrTimer, &due, 0, NULL, NULL, FALSE)) { WaitForSingleObject(g_hrTimer, 2); return; }
  }
  LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
  do { YieldProcessor(); QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 10000 < f.QuadPart * 2);
}
static void install_precise_limiter(BYTE *base) {
  static const BYTE pat[] = {0xB9,0x01,0x00,0x00,0x00,0xFF,0x15};
  BYTE *p = base + 0x7a2e4;
  if (IsBadReadPtr(p, 16) || memcmp(p, pat, sizeof pat)) { logf_("limitador preciso: padrao nao encontrado"); return; }
  // espaco livre (int3) na secao de codigo para guardar o ponteiro da nossa funcao
  BYTE *cave = NULL;
  for (BYTE *q = base + 0x7a400; q < base + 0x400000; q++) {
    int ok = 1; for (int k = 0; k < 24; k++) if (q[k] != 0xCC) { ok = 0; break; }
    if (ok) { cave = (BYTE *)(((ULONG_PTR)q + 15) & ~(ULONG_PTR)7); break; }
  }
  if (!cave) { logf_("limitador preciso: sem espaco livre"); return; }
  g_hrTimer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /*HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
  timeBeginPeriod(1);
  DWORD old;
  if (!VirtualProtect(cave, 8, PAGE_EXECUTE_READWRITE, &old)) return;
  *(void **)cave = (void *)precise_sleep; VirtualProtect(cave, 8, old, &old);
  INT32 disp = (INT32)(cave - (p + 11));
  if (!VirtualProtect(p + 7, 4, PAGE_EXECUTE_READWRITE, &old)) return;
  *(INT32 *)(p + 7) = disp; VirtualProtect(p + 7, 4, old, &old);
  FlushInstructionCache(GetCurrentProcess(), p, 16);
  logf_("limitador preciso: ativo (timer de alta resolucao %s)", g_hrTimer ? "sim" : "nao, usando espera ativa");
}

static DWORD WINAPI gfx_only(LPVOID u) { (void)u; Sleep(15000); log_gfx(); return 0; }

static void init_patch(void) {
  BYTE *base = (BYTE *)GetModuleHandleW(NULL);
  IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
  IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
  BYTE *hitFps = NULL, *hitDt = NULL;

  // cvttss2si r8, [rip+X] ; mov r14,[rsp+..] ; mov rax,rbx ; cqo   (ticks por quadro = freq / 60)
  static const char pFps[] = "\xF3\x4C\x0F\x2C\x05\0\0\0\0\x4C\x8B\xB4\x24\0\0\0\0\x48\x8B\xC3\x48\x99";
  static const char mFps[] = "xxxxx????xxxx????xxxxx";
  // movss xmm6,[rip+X] ; mov rcx,[rip+..] ; addss xmm0,xmm6     (dt do quadro = 1/60)
  static const char pDt[] = "\xF3\x0F\x10\x35\0\0\0\0\x48\x8B\x0D\0\0\0\0\xF3\x0F\x58\xC6";
  static const char mDt[] = "xxxx????xxx????xxxx";

  for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
    if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
    if (s->Misc.VirtualSize > 64u * 1024 * 1024) continue; // pula a secao gigante da protecao
    BYTE *b = base + s->VirtualAddress;
    if (!hitFps) hitFps = find(b, s->Misc.VirtualSize, pFps, mFps);
    if (!hitDt) hitDt = find(b, s->Misc.VirtualSize, pDt, mDt);
  }
  if (!hitFps || !hitDt) {
    logf_("ERRO: padroes nao encontrados (fps=%p dt=%p). Versao do jogo diferente? Nada foi alterado.", hitFps, hitDt);
    return;
  }
  g_fps = (float *)(hitFps + 9 + *(INT32 *)(hitFps + 5));
  g_dt = (float *)(hitDt + 8 + *(INT32 *)(hitDt + 4));
  if (*g_fps != 60.0f || *g_dt < 0.0166f || *g_dt > 0.0167f) {
    logf_("ERRO: valores inesperados (fps=%f dt=%f). Nada foi alterado.", *g_fps, *g_dt);
    return;
  }
  // Copias vizinhas (60.0 e 1/60) usadas por alguns contadores por quadro.
  if (g_fps[1] == 60.0f) g_fps2 = &g_fps[1];
  if (g_fps[2] == *g_dt && &g_fps[2] != g_dt) g_dt2 = &g_fps[2];

  apply();
  g_jumpScale = g_jumpScaleCfg >= 0.0f ? g_jumpScaleCfg : (g_pDt ? g_target / 60.0f * g_jumpAutoMul : 1.0f);
  if (g_animDiag) install_anim_diag(base);
  if (g_precise) install_precise_limiter(base);
  if (g_fix60) fix_60_consts(base);
  if (g_smoothAnim) fix_anim_round(base);
  if (g_vsyncOffCfg) { g_vsyncOff = 1; install_vsync_off(base, nt); }
  if (g_jumpScale <= 0.0f) g_jumpScale = 1.0f;
  if (g_jumpScale != 1.0f || g_noTrail) install_jump_fix(base, nt);
  if (g_noTrail) logf_("rastro do personagem desligado (DisableTrail=1)");
  logf_("RaymanFPS v1.1 | OK: alvo %.2f FPS, dt %.6f s (fps@%p dt@%p fps2@%p dt2@%p)",
        g_target, 1.0f / g_target, g_fps, g_dt, g_fps2, g_dt2);
  HANDLE h = CreateThread(NULL, 0, watcher, NULL, 0, NULL);
  if (h) CloseHandle(h);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID res) {
  (void)res;
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(inst);
    GetModuleFileNameW(inst, g_dir, MAX_PATH);
    wchar_t *sl = wcsrchr(g_dir, L'\\');
    if (sl) sl[1] = 0;
    load_real();
    g_target = pick_target();
    if (g_extra[0]) { HANDLE h = CreateThread(NULL, 0, load_extra, NULL, 0, NULL); if (h) CloseHandle(h); }
    if (g_target > 0.f && g_target != 60.0f) init_patch();
    else logf_("mod desligado ou alvo = 60, nada alterado");
    if (!g_fps) { HANDLE h = CreateThread(NULL, 0, gfx_only, NULL, 0, NULL); if (h) CloseHandle(h); }
  }
  return TRUE;
}
