// CSO Atmos Calibration Sweeps - CSOAtmosCalibrationSweeps.cpp
// Copyright (c) 2026 CSOCSO (https://www.youtube.com/@CSOCSO). MIT License.
//
// Forwards REW's measurement sound to ONE chosen speaker of an Atmos system, including the front wides and
// every height position, through Windows spatial audio ("Dolby Atmos for home theater") to the receiver over HDMI.
//
// How it works:
//   REW plays into a virtual audio cable (for example VB-Audio "CABLE Input") instead of the receiver.
//   This app records the other end of the cable ("CABLE Output") and plays it live:
//     - REW's sweep channel goes to the speaker picked on the page,
//     - REW's other channel (the acoustic timing reference, if used) goes to the reference speaker picked on the page.
//   A speaker is reached either as a fixed channel (L, R, C, LFE, Ls, Rs, Lrs, Rrs and the four top channels)
//   or as a dynamic object placed exactly on that speaker's spot (wides and heights by default).
//   The page is the file index.html next to this program, served on http://localhost:8767.
//
// Build: Visual Studio, Console App (C++), x64, Release, C++17 or later, Windows 10/11.
//        C/C++ > Code Generation > Runtime Library: /MT. (The no-console-window setting is in the #pragma below.)
// Needs: Windows sound settings > your HDMI device (the receiver) is the DEFAULT output device and has
//        Spatial sound = "Dolby Atmos for home theater" (needs the Dolby Access app).

#pragma comment(linker, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")   // no console window
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <objbase.h>
#include <propidl.h>
#include <shellapi.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <SpatialAudioClient.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <tlhelp32.h>
#include <mmreg.h>
#include <avrt.h>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "avrt.lib")

using Microsoft::WRL::ComPtr;

// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, written out here so no extra header or GUID library is needed
static const GUID kSubFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

// PKEY_Device_FriendlyName (a device's name), written out here so no extra header or GUID library is needed
static const PROPERTYKEY kFriendlyName = { {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14 };

static const int   PORT = 8767;          // the Room Panner uses 8765, the Object Viewer 8766
static const int   SR = 48000;
static const float UPPER = 0.52f;        // ceiling objects: horizontal reach, the same as the Room Panner (tested on a receiver)
static const float TEST_GAIN_SPK = 0.2468f;   // 500-2000 Hz test noise: the same level as the first version's noise (about -31 dBFS RMS)
static const float TEST_GAIN_LFE = 4.538f;    // 30-80 Hz test noise for the subwoofer: 10 dB louder than the speaker noise

// ---------------- log --------------------------------------------------------------------
static std::mutex gLogMu;
static std::string gLogText, gLogPath, gDataDir;
static std::atomic<int> gIssues{0}, gSeen{0};
static void Log(int lvl, const char* fmt, ...) {
    char msg[1024]; va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof(msg), fmt, ap); va_end(ap);
    time_t t = time(nullptr); tm lt = {}; localtime_s(&lt, &t);
    char ts[32]; strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &lt);
    std::string line = std::string(ts) + (lvl >= 2 ? "  ERROR  " : lvl == 1 ? "  WARN   " : "  info   ") + msg + "\n";
    std::lock_guard<std::mutex> lk(gLogMu);
    if (lvl > 0) ++gIssues;
    gLogText += line;
    if (gLogText.size() > 200000) gLogText.erase(0, gLogText.size() - 150000);
    if (!gLogPath.empty()) { std::ofstream f(gLogPath, std::ios::app | std::ios::binary); f << line; }
}
static std::string JsonEsc(const std::string& in) {
    std::string o; o.reserve(in.size() + 16);
    for (unsigned char c : in) {
        if (c == '"') o += "\\\""; else if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n";
        else if (c == '\r') {} else if (c == '\t') o += "\\t"; else if (c < 0x20) o += ' '; else o += (char)c;
    }
    return o;
}
static std::string Utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static std::string ExeDir() {
    char path[MAX_PATH]; GetModuleFileNameA(nullptr, path, MAX_PATH);
    std::string s(path); return s.substr(0, s.find_last_of("\\/") + 1);
}
static std::string ReadFile(const std::string& f) {
    std::ifstream in(f, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str();
}
static void InitLog() {
    namespace fs = std::filesystem;
    char ad[MAX_PATH]; DWORD n = GetEnvironmentVariableA("APPDATA", ad, MAX_PATH);
    gDataDir = (n && n < MAX_PATH ? std::string(ad) : std::string(".")) + "\\CSO Atmos Calibration Sweeps\\";
    std::error_code ec;
    fs::create_directories(gDataDir, ec);
    const std::string cur = gDataDir + "log.txt", old = gDataDir + "log-previous.txt";
    fs::remove(old, ec); fs::rename(cur, old, ec);
    gLogPath = cur;
    { std::ofstream f(cur, std::ios::trunc | std::ios::binary); }
}

// ---------------- speakers ---------------------------------------------------------------
// Page coordinates: x -1 left..+1 right, y -1 back..+1 front, z 0 ear level..1 ceiling (as in the Room Panner).
struct Spk { const char* id; AudioObjectType fixed; float x, y, z; };
static const int NSPK = 16;
// Heights: Windows has one fixed channel pair for the front of the ceiling and one for the back. The receiver plays them
// on whichever height pairs are assigned: front heights or top front (Ltf/Rtf), rear heights or top rear (Ltr/Rtr).
// Only the front wides and top middle have no fixed channel: those go as an object placed on the speaker's spot.
static const Spk SPK[NSPK] = {
    {"L",   AudioObjectType_FrontLeft,     -1.f,  1.f,   0.f},
    {"C",   AudioObjectType_FrontCenter,    0.f,  1.f,   0.f},
    {"R",   AudioObjectType_FrontRight,     1.f,  1.f,   0.f},
    {"Lw",  AudioObjectType_None,          -1.f,  0.68f, 0.f},
    {"Rw",  AudioObjectType_None,           1.f,  0.68f, 0.f},
    {"Ls",  AudioObjectType_SideLeft,      -1.f,  0.f,   0.f},
    {"Rs",  AudioObjectType_SideRight,      1.f,  0.f,   0.f},
    {"Lrs", AudioObjectType_BackLeft,      -1.f, -1.f,   0.f},
    {"Rrs", AudioObjectType_BackRight,      1.f, -1.f,   0.f},
    {"LFE", AudioObjectType_LowFrequency,   0.f,  1.f,   0.f},
    {"Ltf", AudioObjectType_TopFrontLeft,  -1.f,  0.52f, 1.f},
    {"Rtf", AudioObjectType_TopFrontRight,  1.f,  0.52f, 1.f},
    {"Ltm", AudioObjectType_None,          -1.f,  0.f,   1.f},
    {"Rtm", AudioObjectType_None,           1.f,  0.f,   1.f},
    {"Ltr", AudioObjectType_TopBackLeft,   -1.f, -0.52f, 1.f},
    {"Rtr", AudioObjectType_TopBackRight,   1.f, -0.52f, 1.f}};
static int SpkIndex(const std::string& id) {
    for (int i = 0; i < NSPK; ++i) if (id == SPK[i].id) return i;
    return -1;
}

// What the page has chosen. Read by the audio thread once per update, under the mutex.
static const int NCH = 16;                 // channels read from the cable (REW's EXCL driver offers up to 16)
struct Route {
    int sweep = -1;            // normal mode: speaker that gets REW's sweep channel (-1 none)
    int ref = -1;              // normal mode: speaker that gets REW's other channel: -1 not played, -2 same speaker as the sweep
    int test = -1;             // speaker that plays test noise (-1 off); while on, REW's sound is not played
    int sweepCh = 0;           // normal mode: REW's sweep channel in the cable: 0 left, 1 right (the other one is the timing reference)
    bool seq = true;           // every cable channel goes to its own speaker (map); REW picks the speaker with its Output channel
    int map[NCH];              // speaker for each cable channel (-1 none)
    bool useObj[NSPK];         // true: dynamic object at pos; false: the fixed channel
    float pos[NSPK][3];
    Route() { // REW's EXCL channel order: L R C LFE BL BR SL SR Lss Rss Ltf Rtf Lts Rts Ltr Rtr
              static const char* REWMAP[NCH] = {"L","R","C","LFE","Lrs","Rrs","Ls","Rs","Lw","Rw","Ltf","Rtf","Ltm","Rtm","Ltr","Rtr"};
              for (int c = 0; c < NCH; ++c) map[c] = SpkIndex(REWMAP[c]);
              for (int i = 0; i < NSPK; ++i) { useObj[i] = SPK[i].fixed == AudioObjectType_None;
                                                pos[i][0] = SPK[i].x; pos[i][1] = SPK[i].y; pos[i][2] = SPK[i].z; } }
};
static std::mutex gRouteMu;
static Route gRoute;

// ---------------- state shown on the page ------------------------------------------------
// gState: 0 starting / reconnecting, 1 running, 2 spatial sound (Atmos) is off, 3 the receiver's sound was lost (retrying),
//         4 the default playback device is the virtual cable, not the receiver
static std::atomic<int>  gState{0};
static std::atomic<int>  gDyn{0};
static std::atomic<int>  gFixedMask{0};   // bit i: speaker i's fixed channel could be opened
static std::mutex gRxMu;
static std::string gRxName;               // name of the default playback device
// gCapState: 0 cable not found, 1 recording, 2 busy (another program took it), 3 other error
static std::atomic<int>  gCapState{0};
static std::atomic<int>  gCapCh{0};       // channels the cable delivers (2, or 16 when set to 16 channels)
static std::atomic<float> gPeak[NCH];     // per cable channel, dBFS (meters)
static std::atomic<float> gOutPeak{-120.f};
static std::atomic<int>  gFillMs{0};
static std::mutex gCapMu;
static std::string gCapWant;              // capture device name to use (UTF-8); empty: automatic
static std::string gCapName, gCapMsg;     // in use, or why not
static std::atomic<int> gCapGen{0};       // changes when the page picks another device
static std::atomic<int> gOthers{0};       // bit 0: Atmos Room Panner running, bit 1: Atmos Object Player running

// ---------------- ring buffer: cable -> speakers (one writer, one reader) -----------------
static const uint64_t RING = 1u << 17;    // frames (2.7 s)
static float gRing[RING * NCH];
static std::atomic<uint64_t> gW{0}, gR{0};
static std::atomic<uint64_t> gQuietFrames{0};   // how long the cable has been near-silent (frames)
static std::atomic<uint64_t> gZeroFrames{0};    // how long the cable has been completely silent: REW not playing at all (frames)

// What arrives on each channel: how long the current or last burst of sound lasted, and when it ended.
// A sweep lasts seconds, a timing chirp well under a second. The page uses this to spot wrong settings,
// and the app uses it to lock the speaker choice while REW plays.
struct Act { bool on = false; uint64_t start = 0, last = 0; };
static Act gAct[NCH];
static uint64_t gFramesIn = 0;
static std::atomic<int> gRunMs[NCH];
static std::atomic<ULONGLONG> gEndTick[NCH], gShortTick[NCH];
static std::atomic<bool> gOnNow[NCH];
static std::atomic<ULONGLONG> gLastSound{0};   // last time any channel had sound: the speaker choice stays locked 1.5 s after it

// ---- clock matching: how fast the cable and the receiver really run ----
// Each side's sample count is noted against the PC's precise clock every 0.1 s for the last 60 s, and a straight
// line through those points gives its true rate. Their ratio is how fast the app must read the cable to keep pace
// with the receiver, without ever skipping or pausing.
struct RateEst {
    std::mutex mu; std::vector<std::pair<double, double>> pts; double lastT = -1;
    void Reset() { std::lock_guard<std::mutex> lk(mu); pts.clear(); lastT = -1; }
    void Add(double t, double frames) {
        std::lock_guard<std::mutex> lk(mu);
        if (lastT >= 0 && t - lastT < 0.1) return;
        lastT = t; pts.push_back({t, frames});
        size_t k = 0; while (k + 1 < pts.size() && t - pts[k].first > 60.0) ++k;
        if (k) pts.erase(pts.begin(), pts.begin() + k);
    }
    bool Rate(double& rate, double& span) {   // frames per second, and how many seconds of data it is based on
        std::lock_guard<std::mutex> lk(mu);
        if (pts.size() < 30) return false;
        const double t0 = pts.front().first, f0 = pts.front().second;
        double st = 0, sf = 0, stt = 0, stf = 0; const double n = (double)pts.size();
        for (auto& q : pts) { double t = q.first - t0, f = q.second - f0; st += t; sf += f; stt += t * t; stf += t * f; }
        const double d = n * stt - st * st; if (d <= 0) return false;
        rate = (n * stf - st * sf) / d; span = pts.back().first - t0;
        return rate > 1000;
    }
};
static RateEst gCapRate, gOutRate;
static std::atomic<float> gClockPpm{0.f};   // receiver vs cable, for the page
static std::atomic<int> gClockSpan{0};      // seconds of data behind that number
static double QpcSeconds() { static LARGE_INTEGER f = {}; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER c; QueryPerformanceCounter(&c); return (double)c.QuadPart / (double)f.QuadPart; }

static void InitState() {
    for (int c = 0; c < NCH; ++c) { gPeak[c] = -120.f; gRunMs[c] = 0; gEndTick[c] = 0; gShortTick[c] = 0; gOnNow[c] = false; }
}
static bool Locked() {
    for (int c = 0; c < NCH; ++c) if (gOnNow[c].load()) return true;
    ULONGLONG t = gLastSound.load();
    return t && GetTickCount64() - t < 1500;
}

static void Push(const float* in, UINT32 frames, int chans, bool silent) {
    uint64_t w = gW.load(std::memory_order_relaxed);
    float pk[NCH] = {};
    bool allZero = true;
    const int nc = std::min(chans, NCH);
    for (UINT32 i = 0; i < frames; ++i) {
        float* o = &gRing[(w % RING) * NCH];
        for (int c = 0; c < NCH; ++c) {
            float v = (!silent && in && c < nc) ? in[i * chans + c] : 0.f;
            o[c] = v;
            if (v != 0.f) allZero = false;
            pk[c] = std::max(pk[c], std::fabs(v));
        }
        ++w;
    }
    gW.store(w, std::memory_order_release);
    float mx = 0.f; for (int c = 0; c < NCH; ++c) mx = std::max(mx, pk[c]);
    if (mx < 1e-3f) gQuietFrames += frames; else gQuietFrames = 0;   // below -60 dBFS (dither included) counts as quiet
    if (allZero) gZeroFrames += frames; else gZeroFrames = 0;
    gFramesIn += frames;
    const ULONGLONG now = GetTickCount64();
    for (int c = 0; c < NCH; ++c) {   // sound above -50 dBFS counts; gaps under 50 ms don't end a burst
        Act& A = gAct[c];
        if (pk[c] > 0.00316f) { if (!A.on) { A.on = true; A.start = gFramesIn - frames; } A.last = gFramesIn; gLastSound = now; }
        else if (A.on && gFramesIn - A.last > (uint64_t)SR / 20) {
            A.on = false; gEndTick[c] = now;
            uint64_t len = (A.last - A.start) * 1000 / SR;
            if (len > 30 && len < 1000) gShortTick[c] = now;
        }
        if (A.on) gRunMs[c] = (int)((A.last - A.start) * 1000 / SR);
        gOnNow[c] = A.on;
        float o = gPeak[c].load(), n = pk[c] > 1e-6f ? 20.f * std::log10(pk[c]) : -120.f;   // meters: fast attack, slow fall
        gPeak[c] = n > o ? n : std::max(n, o - 0.4f);
    }
}
// ---------------- recording from the virtual cable -----------------------------------------
static std::string HrText(HRESULT hr) { char b[32]; snprintf(b, sizeof(b), "0x%08lX", (unsigned long)hr); return b; }
static bool IsBusy(HRESULT hr) { return hr == AUDCLNT_E_DEVICE_IN_USE || hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED; }
static const char* kBusyMsg =
    "Another program took the cable. Usually that is REW using CABLE Output as its microphone. "
    "In REW: Preferences > Soundcard > Input device: choose your measurement mic (UMIK-1), not CABLE Output "
    "(with no mic connected, choose any other input). Also untick \"Allow applications to take exclusive control\" for CABLE Output "
    "(Windows key + R, mmsys.cpl, Recording, CABLE Output, Properties, Advanced). This app tries again every few seconds.";

static void ProAudio() { DWORD idx = 0; AvSetMmThreadCharacteristicsW(L"Pro Audio", &idx); }   // Windows lets this thread run on time, even when the PC is busy
static std::atomic<ULONGLONG> gGlitchTick{0};   // last time sound was lost while REW played

static void CaptureLoop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ProAudio();
    std::string lastMsg;
    auto setMsg = [&](const std::string& name, const std::string& msg, int lvl) {
        { std::lock_guard<std::mutex> lk(gCapMu); gCapName = name; gCapMsg = msg; }
        if (msg != lastMsg) { if (!msg.empty()) Log(lvl, "%s", msg.c_str()); lastMsg = msg; }
    };
    while (true) {
        const int gen = gCapGen.load();
        std::string want; { std::lock_guard<std::mutex> lk(gCapMu); want = gCapWant; }
        ComPtr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) { Sleep(1000); continue; }
        ComPtr<IMMDeviceCollection> col;
        ComPtr<IMMDevice> dev; std::string devName;
        if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col))) {
            UINT cnt = 0; col->GetCount(&cnt);
            for (UINT i = 0; i < cnt && !dev; ++i) {
                ComPtr<IMMDevice> d; if (FAILED(col->Item(i, &d))) continue;
                ComPtr<IPropertyStore> ps; if (FAILED(d->OpenPropertyStore(STGM_READ, &ps))) continue;
                PROPVARIANT pv; PropVariantInit(&pv);
                std::string nm;
                if (SUCCEEDED(ps->GetValue(kFriendlyName, &pv)) && pv.vt == VT_LPWSTR) nm = Utf8(pv.pwszVal);
                PropVariantClear(&pv);
                std::string lo = nm; for (char& ch : lo) ch = (char)tolower((unsigned char)ch);
                bool match = want.empty() ? (lo.find("cable output") != std::string::npos || (lo.find("vb-audio") != std::string::npos && lo.find("16") == std::string::npos)) : nm == want;
                if (match) { dev = d; devName = nm; }
            }
        }
        if (!dev) {
            gCapState = 0;
            setMsg("", want.empty() ? "The virtual cable was not found. Install VB-Audio Virtual Cable (vb-audio.com), restart the PC if asked, then start this app again."
                                    : "The recording device \"" + want + "\" is not connected. Pick another one under \"REW's sound comes in on\".", 1);
            for (int k = 0; k < 20 && gCapGen.load() == gen; ++k) Sleep(100);
            continue;
        }
        ComPtr<IAudioClient> ac;
        HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(ac.GetAddressOf()));
        // Use the cable's own format (2 or 16 channels). Windows only accepts more than 2 channels in the
        // "extensible" format, so take Windows' own description of the cable when it is already 48 kHz float,
        // and otherwise ask for 48 kHz float with the same channels and let Windows convert.
        int chans = 2;
        HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        WAVEFORMATEX* mix = nullptr;
        if (SUCCEEDED(hr)) hr = ac->GetMixFormat(&mix);
        if (SUCCEEDED(hr) && mix) {
            chans = std::clamp((int)mix->nChannels, 1, NCH);
            const bool isFloat = mix->wBitsPerSample == 32 && (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22 && IsEqualGUID(reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->SubFormat, kSubFloat)));
            if (mix->nSamplesPerSec != (DWORD)SR)
                Log(1, "\"%s\" is set to %lu Hz. Set it to 48000 Hz (Windows key + R, mmsys.cpl, Recording, %s, Properties, Advanced), so the sweep is not resampled.",
                    devName.c_str(), (unsigned long)mix->nSamplesPerSec, devName.c_str());
            if (isFloat && mix->nSamplesPerSec == (DWORD)SR && (int)mix->nChannels == chans) {
                hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 2000000 /* 200 ms: room for a busy moment */, 0, mix, nullptr);
            } else {
                WAVEFORMATEXTENSIBLE x = {};
                x.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; x.Format.nChannels = (WORD)chans; x.Format.nSamplesPerSec = SR;
                x.Format.wBitsPerSample = 32; x.Format.nBlockAlign = (WORD)(4 * chans); x.Format.nAvgBytesPerSec = SR * 4 * chans;
                x.Format.cbSize = 22; x.Samples.wValidBitsPerSample = 32; x.SubFormat = kSubFloat;
                x.dwChannelMask = (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22) ? reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask : (chans == 2 ? 3u : 0u);
                hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED,
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                    2000000, 0, &x.Format, nullptr);
            }
            CoTaskMemFree(mix);
        }
        if (SUCCEEDED(hr)) hr = ac->SetEventHandle(ev);
        ComPtr<IAudioCaptureClient> cap;
        if (SUCCEEDED(hr)) hr = ac->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(cap.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = ac->Start();
        if (FAILED(hr)) {
            if (IsBusy(hr)) { gCapState = 2; setMsg(devName, kBusyMsg, 2); }
            else { gCapState = 3; setMsg(devName, "Could not record from \"" + devName + "\" (error " + HrText(hr) + "). This app tries again every few seconds.", 2); }
            CloseHandle(ev);
            for (int k = 0; k < 30 && gCapGen.load() == gen; ++k) Sleep(100);
            continue;
        }
        gCapState = 1; gCapCh = chans; gCapRate.Reset();
        setMsg(devName, "", 0);
        Log(0, "Listening to \"%s\", %d channels (REW's sound comes in here).", devName.c_str(), chans);
        while (gCapGen.load() == gen) {
            if (WaitForSingleObject(ev, 200) != WAIT_OBJECT_0) continue;
            UINT32 pk = 0;
            while (SUCCEEDED(cap->GetNextPacketSize(&pk)) && pk > 0) {
                BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
                UINT64 devPos = 0, qpcPos = 0;
                if (FAILED(cap->GetBuffer(&data, &frames, &flags, &devPos, &qpcPos))) { pk = 0; break; }
                if (!(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) && qpcPos) gCapRate.Add((double)qpcPos * 1e-7, (double)gFramesIn);
                if ((flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) && gFramesIn > (uint64_t)SR && Locked()) {   // Windows says some of the cable's sound was lost
                    static ULONGLONG lastW = 0; const ULONGLONG nowT = GetTickCount64(); gGlitchTick = nowT;
                    if (nowT - lastW > 10000) { lastW = nowT; Log(1, "Some of REW's sound was lost on the way from the cable during a measurement. Measure that speaker again."); }
                }
                Push(reinterpret_cast<const float*>(data), frames, chans, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
                cap->ReleaseBuffer(frames);
            }
            if (FAILED(hr = ac->GetCurrentPadding(&pk))) {
                if (IsBusy(hr)) { gCapState = 2; setMsg(devName, kBusyMsg, 2); }
                else { gCapState = 3; setMsg(devName, "Listening to the cable stopped (error " + HrText(hr) + "). Trying again.", 2); }
                break;
            }
        }
        ac->Stop(); CloseHandle(ev);
        if (gCapState == 1) gCapState = 3;
        Sleep(500);
    }
}

// ---------------- test noise: band-limited, steady -----------------------------------------
static uint32_t rngState = 22222u;
static float White() { rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5; return (rngState / 2147483648.0f) - 1.0f; }
struct Biquad {   // RBJ cookbook, Q 0.7071
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Set(bool high, float f) {
        const float w0 = 6.2831853f * f / SR, al = std::sin(w0) / (2.f * 0.70710678f), c = std::cos(w0), a0 = 1.f + al;
        if (high) { b0 = (1 + c) / 2; b1 = -(1 + c); b2 = (1 + c) / 2; } else { b0 = (1 - c) / 2; b1 = 1 - c; b2 = (1 - c) / 2; }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 = -2.f * c / a0; a2 = (1.f - al) / a0;
    }
    float Run(float x) { float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};
struct BandNoise {   // white noise through two high-pass and two low-pass filters
    Biquad f[4]; float gain;
    BandNoise(float lo, float hi, float g) : gain(g) { f[0].Set(true, lo); f[1].Set(true, lo); f[2].Set(false, hi); f[3].Set(false, hi); }
    float Next() { float x = White(); for (Biquad& q : f) x = q.Run(x); return x * gain; }
};
static BandNoise gSpkNoise(500.f, 2000.f, TEST_GAIN_SPK), gLfeNoise(30.f, 80.f, TEST_GAIN_LFE);
static float gFade = 0.f;   // 10 ms fade in and out, so the test noise starts and stops without a click

// ---------------- other Atmos apps that may hold the receiver's Atmos sound ------------------
static void CheckOthers() {
    int m = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe = {}; pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            std::string n = Utf8(pe.szExeFile); for (char& ch : n) ch = (char)tolower((unsigned char)ch);
            if (n.find("atmospanner") != std::string::npos || n.find("atmos room panner") != std::string::npos || n.find("atmos.room.panner") != std::string::npos) m |= 1;
            if (n.find("atmosobjectplayer") != std::string::npos) m |= 2;
        }
        CloseHandle(snap);
    }
    gOthers = m;
}

// ---------------- playing to the receiver ---------------------------------------------------
static std::string gLastAudioMsg;
static void AudioLog(int lvl, const std::string& m) { if (m != gLastAudioMsg) { Log(lvl, "%s", m.c_str()); gLastAudioMsg = m; } }
static const int MAXOBJ = 16;   // dynamic objects: one per speaker that is reached as an object (sequential mode can use many)

static void RunAudio() {   // returns when the receiver's sound is lost; the caller tries again
    HRESULT hr;
    ComPtr<IMMDeviceEnumerator> en;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    if (FAILED(hr)) { gState = 3; AudioLog(2, "Windows' audio device list is not available (error " + HrText(hr) + "). Trying again."); return; }
    ComPtr<IMMDevice> dev;
    hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    if (FAILED(hr)) { gState = 3; AudioLog(2, "There is no default playback device in Windows. Turn the receiver on and make it the default playback device. Trying again."); return; }
    std::string nm;
    {
        ComPtr<IPropertyStore> ps; PROPVARIANT pv; PropVariantInit(&pv);
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps)) && SUCCEEDED(ps->GetValue(kFriendlyName, &pv)) && pv.vt == VT_LPWSTR) nm = Utf8(pv.pwszVal);
        PropVariantClear(&pv);
    }
    { std::lock_guard<std::mutex> lk(gRxMu); gRxName = nm; }
    std::string lo = nm; for (char& ch : lo) ch = (char)tolower((unsigned char)ch);
    if (lo.find("cable") != std::string::npos) {
        gState = 4;
        AudioLog(2, "Windows plays sound to the virtual cable instead of the receiver. Windows key + R, mmsys.cpl, Playback: click your receiver and press Set Default. This app tries again every few seconds.");
        return;
    }
    ComPtr<ISpatialAudioClient> sac;
    hr = dev->Activate(__uuidof(ISpatialAudioClient), CLSCTX_INPROC_SERVER, nullptr, reinterpret_cast<void**>(sac.GetAddressOf()));
    WAVEFORMATEX fmt = {};
    fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT; fmt.nChannels = 1; fmt.nSamplesPerSec = SR;
    fmt.wBitsPerSample = 32; fmt.nBlockAlign = 4; fmt.nAvgBytesPerSec = SR * 4; fmt.cbSize = 0;
    UINT32 maxDyn = 0;
    if (SUCCEEDED(hr)) hr = sac->IsAudioObjectFormatSupported(&fmt);
    if (SUCCEEDED(hr)) sac->GetMaxDynamicObjectCount(&maxDyn);
    gDyn = (int)maxDyn;
    if (FAILED(hr) || maxDyn == 0) {
        gState = 2;
        AudioLog(2, "Dolby Atmos is off for \"" + nm + "\". Windows Sound settings: click it, then Spatial sound: Dolby Atmos for home theater (needs the Dolby Access app). This app tries again every few seconds.");
        return;
    }
    AudioObjectType nativeMask = AudioObjectType_None;
    sac->GetNativeStaticObjectTypeMask(&nativeMask);
    UINT32 want = 0;
    for (int i = 0; i < NSPK; ++i) if (SPK[i].fixed != AudioObjectType_None && ((UINT32)nativeMask & (UINT32)SPK[i].fixed)) want |= (UINT32)SPK[i].fixed;

    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    SpatialAudioObjectRenderStreamActivationParams p = {};
    p.ObjectFormat = &fmt;
    p.StaticObjectTypeMask = (AudioObjectType)want;
    p.MinDynamicObjectCount = 0;
    p.MaxDynamicObjectCount = std::min<UINT32>(MAXOBJ, maxDyn);
    p.Category = AudioCategory_Other;
    p.EventHandle = ev;
    p.NotifyObject = nullptr;
    PROPVARIANT pv; PropVariantInit(&pv);
    pv.vt = VT_BLOB; pv.blob.cbSize = sizeof(p); pv.blob.pBlobData = reinterpret_cast<BYTE*>(&p);
    ComPtr<ISpatialAudioObjectRenderStream> stream;
    hr = sac->ActivateSpatialAudioStream(&pv, __uuidof(ISpatialAudioObjectRenderStream), reinterpret_cast<void**>(stream.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = stream->Start();
    if (FAILED(hr)) {
        gState = 3; CloseHandle(ev);
        AudioLog(2, "Could not start Atmos sound on \"" + nm + "\" (error " + HrText(hr) + "). Another program may be using the receiver's Atmos sound. Trying again.");
        return;
    }
    gState = 1;
    AudioLog(0, "Atmos sound is running on \"" + nm + "\" (" + std::to_string(maxDyn) + " objects available).");

    ComPtr<ISpatialAudioObject> fixedObj[NSPK];
    ComPtr<ISpatialAudioObject> dyn[MAXOBJ];
    const int nDyn = (int)std::min<UINT32>(MAXOBJ, maxDyn);
    bool init = false, primed = false;   // primed: reading REW's sound
    const double TARGET = SR * 50 / 1000.0;      // keep about 50 ms of REW's sound waiting
    // Windowed-sinc interpolation: 48 taps, flat to 20 kHz (-0.1 dB at 21 kHz). 256 phases, blended linearly.
    const int HALF = 24, TAPS = 2 * HALF, PH = 256;
    static std::vector<float> kern;
    if (kern.empty()) {
        kern.resize((size_t)(PH + 1) * TAPS);
        auto bessel0 = [](double x) { double s = 1, t = 1; for (int k = 1; k < 30; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
        const double fc = 0.96, beta = 9.0, PI = 3.14159265358979;
        for (int p = 0; p <= PH; ++p) {
            const double frac = (double)p / PH; double sum = 0;
            for (int k = 0; k < TAPS; ++k) {
                const double t = (k - HALF + 1) - frac, u = t / HALF;
                const double win = std::fabs(u) < 1 ? bessel0(beta * std::sqrt(1 - u * u)) / bessel0(beta) : 0;
                const double x = PI * fc * t, sinc = std::fabs(x) < 1e-9 ? 1.0 : std::sin(x) / x;
                const double h = fc * sinc * win; kern[(size_t)p * TAPS + k] = (float)h; sum += h;
            }
            for (int k = 0; k < TAPS; ++k) kern[(size_t)p * TAPS + k] = (float)(kern[(size_t)p * TAPS + k] / sum);
        }
    }
    gOutRate.Reset();
    double rpos = 0, ratio = 1.0, held = 1.0, errS = 0;
    bool wasActive = false;
    uint64_t outFrames = 0;
    const uint64_t FADE_OUT = SR * 5 / 1000;     // 5 ms fade just before REW goes completely silent
    const float FADE_IN_STEP = 1.f / (SR * 20 / 1000);   // 20 ms fade in when REW starts after being completely silent
    std::vector<float> ch[NCH], buf, spk[NSPK];
    bool used[NSPK];
    float gIn = 1.f;          // fade-in gain for REW's sound
    uint64_t zeroRun = SR;    // completely silent frames just read (start "silent", so the first sound fades in)
    static int lastTest = -1;
    while (true) {
        if (WaitForSingleObject(ev, 1000) != WAIT_OBJECT_0) continue;
        UINT32 avail = 0, frames = 0;
        hr = stream->BeginUpdatingAudioObjects(&avail, &frames);
        if (FAILED(hr)) break;
        if (!init) {
            int mask = 0;
            for (int i = 0; i < NSPK; ++i)
                if (SPK[i].fixed != AudioObjectType_None && ((UINT32)want & (UINT32)SPK[i].fixed) &&
                    SUCCEEDED(stream->ActivateSpatialAudioObject(SPK[i].fixed, &fixedObj[i]))) mask |= 1 << i;
            gFixedMask = mask;
            init = true;
        }
        for (int k = 0; k < nDyn; ++k)
            if (!dyn[k] && avail > 0 && SUCCEEDED(stream->ActivateSpatialAudioObject(AudioObjectType_Dynamic, &dyn[k]))) --avail;

        Route rt; { std::lock_guard<std::mutex> lk(gRouteMu); rt = gRoute; }

        // ---- REW's sound for this update (all channels): read at the matched speed, with soft starts and stops ----
        gOutRate.Add(QpcSeconds(), (double)outFrames);
        outFrames += frames;
        bool need[NCH] = {};
        if (rt.seq) { for (int c = 0; c < NCH; ++c) need[c] = rt.map[c] >= 0; }
        else { need[0] = need[1] = true; }
        for (int c = 0; c < NCH; ++c) ch[c].assign(frames, 0.f);
        const uint64_t w = gW.load(std::memory_order_acquire);
        const bool active = Locked();   // REW is playing (or did within 1.5 s): keep the speed fixed, never jump
        {   // the speed: cable rate / receiver rate, plus a gentle pull towards 50 ms waiting (only while REW is quiet)
            double rc = 0, rh = 0, sc = 0, sh = 0;
            double ff = 1.0;
            if (gCapRate.Rate(rc, sc) && gOutRate.Rate(rh, sh) && sc > 5 && sh > 5) {
                ff = std::clamp(rc / rh, 0.995, 1.005);
                gClockPpm = (float)((ff - 1.0) * 1e6); gClockSpan = (int)std::min(sc, sh);
            } else gClockSpan = 0;
            const double fill = (double)w - rpos;
            errS += ((fill - TARGET) / SR - errS) * std::min(1.0, (double)frames / (SR * 2.0));   // 2 s smoothing, in seconds
            if (active && !wasActive) held = ff;                                                  // REW starts: freeze the speed
            ratio = active ? held : std::clamp(ff * (1.0 + 0.02 * errS), 0.995, 1.005);
            wasActive = active;
        }
        // start, far behind, or ran empty: jump to 50 ms behind live (never while REW plays, unless it can't be helped)
        if (rpos <= 0 || (double)w - rpos > SR * 1.0 || (!active && (double)w - rpos > SR * 0.4)) { rpos = (double)w - TARGET; primed = true; }
        if (!primed && (double)w - rpos >= TARGET) primed = true;
        // where REW goes completely silent within what is waiting: fade out just before it
        uint64_t silentFrom = UINT64_MAX;
        {
            uint64_t z = w; const uint64_t lo = (uint64_t)std::max(0.0, rpos);
            while (z > lo) {
                const float* f = &gRing[((z - 1) % RING) * NCH]; bool zero = true;
                for (int c = 0; c < NCH; ++c) if (f[c] != 0.f) { zero = false; break; }
                if (!zero) break;
                --z;
            }
            if (z < w && w - z >= FADE_OUT && z > lo) silentFrom = z;
        }
        for (UINT32 i = 0; i < frames; ++i) {
            if (!primed || rpos < HALF) { zeroRun = SR; gIn = 0.f; continue; }   // nothing to read yet: silence
            const uint64_t ip = (uint64_t)std::floor(rpos);
            if (ip + HALF >= w) {   // ran empty (the PC was busy): silence, and wait for 50 ms again
                primed = false; zeroRun = SR; gIn = 0.f;
                static ULONGLONG lastWarn = 0; const ULONGLONG nowT = GetTickCount64();
                if (active) gGlitchTick = nowT;
                if (active && nowT - lastWarn > 10000) { lastWarn = nowT; Log(1, "REW's sound ran out for a moment during a measurement (the PC was busy). Measure that speaker again."); }
                continue;
            }
            const double frac = rpos - (double)ip;
            const float* f0 = &gRing[(ip % RING) * NCH];
            bool zero = true; for (int c = 0; c < NCH; ++c) if (f0[c] != 0.f) { zero = false; break; }
            if (zero) ++zeroRun;
            else { if (zeroRun >= (uint64_t)SR) gIn = 0.f; zeroRun = 0; }   // REW just started after a second or more of total silence: fade in
            gIn = std::min(1.f, gIn + FADE_IN_STEP);
            float g = gIn;
            if (silentFrom != UINT64_MAX && ip < silentFrom && silentFrom - ip <= FADE_OUT) g *= (float)(silentFrom - ip) / FADE_OUT;
            const double pp = frac * PH; const int p0 = std::min((int)pp, PH - 1); const float bl = (float)(pp - p0);
            const float* k0 = &kern[(size_t)p0 * TAPS]; const float* k1 = k0 + TAPS;
            float kb[48];
            for (int k = 0; k < TAPS; ++k) kb[k] = k0[k] + bl * (k1[k] - k0[k]);
            for (int c = 0; c < NCH; ++c) {
                if (!need[c]) continue;
                float acc = 0.f;
                for (int k = 0; k < TAPS; ++k) acc += gRing[((ip - HALF + 1 + k) % RING) * NCH + c] * kb[k];
                ch[c][i] = acc * g;
            }
            rpos += ratio;
        }
        gFillMs = (int)(((double)w - rpos) * 1000 / SR);

        // ---- what each speaker gets ----
        for (int i = 0; i < NSPK; ++i) used[i] = false;
        auto add = [&](int s, const std::vector<float>& src) {
            if (s < 0 || s >= NSPK) return;
            if (!used[s]) { spk[s].assign(frames, 0.f); used[s] = true; }
            for (UINT32 k = 0; k < frames; ++k) spk[s][k] += src[k];
        };
        const bool testing = rt.test >= 0;
        if (testing) lastTest = rt.test;
        static float fade = 0.f;   // 10 ms fade in and out of the test noise
        float outPk = 0.f;
        if (testing || fade > 0.f) {
            std::vector<float> tn(frames);
            BandNoise& bn = (lastTest >= 0 && strcmp(SPK[lastTest].id, "LFE") == 0) ? gLfeNoise : gSpkNoise;
            for (UINT32 k = 0; k < frames; ++k) {
                fade = testing ? std::min(1.f, fade + 1.f / (SR / 100)) : std::max(0.f, fade - 1.f / (SR / 100));
                tn[k] = bn.Next() * fade;
            }
            add(lastTest, tn);
        } else if (rt.seq) {
            for (int c = 0; c < NCH; ++c) if (rt.map[c] >= 0) add(rt.map[c], ch[c]);
        } else {
            const int a = rt.sweep, b = rt.ref == -2 ? rt.sweep : rt.ref;
            add(a, ch[rt.sweepCh]);
            add(b, ch[1 - rt.sweepCh]);
        }
        for (int i = 0; i < NSPK; ++i) if (used[i]) for (UINT32 k = 0; k < frames; ++k) outPk = std::max(outPk, std::fabs(spk[i][k]));

        auto write = [&](ComPtr<ISpatialAudioObject>& ob, const std::vector<float>* src) {
            if (!ob) return;
            BYTE* bf = nullptr; UINT32 by = 0;
            if (FAILED(ob->GetBuffer(&bf, &by)) || !bf) return;
            float* o = reinterpret_cast<float*>(bf);
            UINT32 c = std::min<UINT32>(frames, by / 4);
            for (UINT32 k = 0; k < c; ++k) o[k] = src ? (*src)[k] : 0.f;
            ob->SetVolume(1.0f);
        };
        // fixed channels: a used speaker set to "fixed channel" gets its sound there, all others silence
        for (int i = 0; i < NSPK; ++i) {
            if (!fixedObj[i]) continue;
            write(fixedObj[i], (used[i] && !rt.useObj[i]) ? &spk[i] : nullptr);
        }
        // objects: one for each used speaker that is an object (or has no fixed channel), placed on that speaker
        int slot = 0;
        for (int i = 0; i < NSPK; ++i) {
            if (!used[i]) continue;
            const bool asObj = rt.useObj[i] || !fixedObj[i];
            if (!asObj || slot >= nDyn || !dyn[slot]) continue;
            const float x = std::clamp(rt.pos[i][0], -1.f, 1.f), y = std::clamp(rt.pos[i][1], -1.f, 1.f), z = std::clamp(rt.pos[i][2], 0.f, 1.f);
            const float reach = 1.f - z * (1.f - UPPER);   // ear level: full room; ceiling: kept inside the clean zone (as the Room Panner)
            write(dyn[slot], &spk[i]);
            dyn[slot]->SetPosition(x * reach, z, -y * reach);   // Windows: x right, y up, z towards the back
            ++slot;
        }
        for (; slot < nDyn; ++slot) if (dyn[slot]) write(dyn[slot], nullptr);
        {   // level sent to the speakers: fast attack, slow fall
            float o = gOutPeak.load(), n = outPk > 1e-6f ? 20.f * std::log10(outPk) : -120.f;
            gOutPeak = n > o ? n : std::max(n, o - 0.4f);
        }
        hr = stream->EndUpdatingAudioObjects();
        if (FAILED(hr)) break;
    }
    stream->Stop();
    CloseHandle(ev);
    gState = 3;
    AudioLog(1, "The receiver's sound was reset (error " + HrText(hr) + "). That happens when the receiver changes input, the screen or TV goes to sleep, "
                "the receiver turns off, or Windows sound settings change. Reconnecting by itself.");
}
static void AudioMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ProAudio();
    while (true) { RunAudio(); Sleep(2000); }
}

// ---------------- settings (only the recording device) ---------------------------------------
static void LoadSettings() {
    std::string s = ReadFile(gDataDir + "settings.txt");
    size_t p = s.find("capture=");
    if (p != std::string::npos) {
        size_t e = s.find_first_of("\r\n", p);
        std::lock_guard<std::mutex> lk(gCapMu);
        gCapWant = s.substr(p + 8, e == std::string::npos ? std::string::npos : e - p - 8);
    }
}
static void SaveSettings() {
    std::string c; { std::lock_guard<std::mutex> lk(gCapMu); c = gCapWant; }
    std::ofstream f(gDataDir + "settings.txt", std::ios::trunc | std::ios::binary);
    f << "capture=" << c << "\n";
}

// ---------------- tiny local web server -------------------------------------------------------
static std::string UrlDecode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') o += ' ';
        else if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += s[i];
    }
    return o;
}
static std::string QueryVal(const std::string& q, const std::string& key) {
    size_t p = 0;
    while (p < q.size()) {
        size_t e = q.find('&', p); if (e == std::string::npos) e = q.size();
        std::string kv = q.substr(p, e - p); size_t eq = kv.find('=');
        if (eq != std::string::npos && kv.substr(0, eq) == key) return UrlDecode(kv.substr(eq + 1));
        p = e + 1;
    }
    return "";
}
static void Reply(SOCKET c, const char* status, const char* type, const std::string& body) {
    std::string h = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + type +
        "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
    send(c, h.data(), (int)h.size(), 0);
    if (!body.empty()) send(c, body.data(), (int)body.size(), 0);
}
static std::string CaptureDevicesJson() {
    std::string j = "[";
    ComPtr<IMMDeviceEnumerator> en; ComPtr<IMMDeviceCollection> col;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) &&
        SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col))) {
        UINT cnt = 0; col->GetCount(&cnt);
        for (UINT i = 0; i < cnt; ++i) {
            ComPtr<IMMDevice> d; ComPtr<IPropertyStore> ps;
            if (FAILED(col->Item(i, &d)) || FAILED(d->OpenPropertyStore(STGM_READ, &ps))) continue;
            PROPVARIANT pv; PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(kFriendlyName, &pv)) && pv.vt == VT_LPWSTR) {
                if (j.size() > 1) j += ",";
                j += "\"" + JsonEsc(Utf8(pv.pwszVal)) + "\"";
            }
            PropVariantClear(&pv);
        }
    }
    return j + "]";
}
static std::atomic<ULONGLONG> gByeAt{0};
static std::atomic<ULONGLONG> gLastReq{0};   // time of the last request from a page
static const ULONGLONG BYE_QUIT_MS = 10000;     // after a tab closes, quit if no page comes back within 10 s
static const ULONGLONG QUIT_AFTER_MS = 30ull * 60 * 1000;   // the page has been gone this long: quit

static void HttpServer() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int one = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof(one));
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(PORT);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);   // this PC only
    if (bind(ls, (sockaddr*)&a, sizeof(a)) != 0 || listen(ls, 16) != 0) {
        Log(2, "Could not open the page on port %d: another program is using it. Quit that program and start this app again.", PORT); return;
    }
    while (true) {
        SOCKET c = accept(ls, nullptr, nullptr);
        if (c == INVALID_SOCKET) continue;
        char rb[4096]; int n = recv(c, rb, sizeof(rb) - 1, 0);
        if (n <= 0) { closesocket(c); continue; }
        rb[n] = 0;
        std::string req(rb), target;
        if (req.rfind("GET ", 0) == 0) target = req.substr(4, req.find(' ', 4) - 4);
        std::string path = target, query;
        size_t qm = target.find('?');
        if (qm != std::string::npos) { path = target.substr(0, qm); query = target.substr(qm + 1); }
        if (path != "/bye") { gByeAt = 0; gLastReq = GetTickCount64(); }

        if (path == "/" || path == "/index.html") {
            std::string page = ReadFile(ExeDir() + "index.html");
            if (page.empty()) page = "<!DOCTYPE html><meta charset=utf-8><div style='font:16px sans-serif;max-width:640px'>"
                "<p><b>index.html was not found next to this program.</b></p>"
                "<p>Did you start it from inside the zip? Then Windows only unpacked the program itself.</p>"
                "<ul><li>Close this tab.</li><li>Unzip the whole zip into a folder first.</li><li>Start the .exe from that folder, with index.html next to it.</li></ul>"
                "<p>This copy of the program quits by itself a few seconds after you close this tab.</p></div>"
                "<script>addEventListener('pagehide',()=>{try{fetch('/bye',{keepalive:true})}catch(e){}})</script>";
            Reply(c, "200 OK", "text/html; charset=utf-8", page);
        } else if (path == "/state") {
            std::string cn, cm, rx;
            { std::lock_guard<std::mutex> lk(gCapMu); cn = gCapName; cm = gCapMsg; }
            { std::lock_guard<std::mutex> lk(gRxMu); rx = gRxName; }
            bool seq; { std::lock_guard<std::mutex> lk(gRouteMu); seq = gRoute.seq; }
            const ULONGLONG now = GetTickCount64();
            auto ago = [&](int c) { ULONGLONG t = gEndTick[c].load(); return gOnNow[c].load() ? 0LL : (t ? (long long)(now - t) : -1LL); };
            auto sago = [&](int c) { ULONGLONG t = gShortTick[c].load(); return t ? (long long)(now - t) : -1LL; };
            char nums[768];
            snprintf(nums, sizeof(nums),
                "\"state\":%d,\"dynamic\":%d,\"fixedmask\":%d,\"capstate\":%d,\"capch\":%d,\"in0\":%.1f,\"in1\":%.1f,\"out\":%.1f,\"fill\":%d,"
                "\"run0\":%d,\"run1\":%d,\"ago0\":%lld,\"ago1\":%lld,\"short0\":%lld,\"short1\":%lld,\"locked\":%d,\"seq\":%d,\"others\":%d,\"issues\":%d,\"seen\":%d,\"clock\":%.1f,\"clockspan\":%d,\"glitch\":%lld",
                gState.load(), gDyn.load(), gFixedMask.load(), gCapState.load(), gCapCh.load(), gPeak[0].load(), gPeak[1].load(), gOutPeak.load(), gFillMs.load(),
                gRunMs[0].load(), gRunMs[1].load(), ago(0), ago(1), sago(0), sago(1), Locked() ? 1 : 0, seq ? 1 : 0, gOthers.load(), gIssues.load(), gSeen.load(), gClockPpm.load(), gClockSpan.load(), gGlitchTick.load() ? (long long)(now - gGlitchTick.load()) : -1LL);
            std::string pk = "[", hi = "[", rn = "[", sh = "[";   // per channel: level, ms since sound, length of the last sound, ms since the last short (chirp-length) sound
            for (int c = 0; c < NCH; ++c) {
                char b[48]; snprintf(b, sizeof(b), "%s%.1f", c ? "," : "", gPeak[c].load()); pk += b;
                snprintf(b, sizeof(b), "%s%lld", c ? "," : "", ago(c)); hi += b;
                snprintf(b, sizeof(b), "%s%d", c ? "," : "", gRunMs[c].load()); rn += b;
                snprintf(b, sizeof(b), "%s%lld", c ? "," : "", sago(c)); sh += b;
            }
            std::string j = std::string("{") + nums + ",\"peaks\":" + pk + "],\"agos\":" + hi + "],\"runs\":" + rn + "],\"shorts\":" + sh + "],\"capname\":\"" + JsonEsc(cn) + "\",\"capmsg\":\"" + JsonEsc(cm) + "\",\"rxname\":\"" + JsonEsc(rx) + "\"}";
            Reply(c, "200 OK", "application/json", j);
        } else if ((path == "/route" || path == "/test" || path == "/seq" || path == "/map") && Locked()) {
            Reply(c, "200 OK", "text/plain", "locked");   // REW is playing: no changes until 1.5 s after it stops
        } else if (path == "/seq") {     // on = 0/1: sequential mode
            std::lock_guard<std::mutex> lk(gRouteMu);
            gRoute.seq = QueryVal(query, "on") == "1";
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/map") {     // c = cable channel 0..15, s = speaker id or none
            int ch = atoi(QueryVal(query, "c").c_str());
            if (ch >= 0 && ch < NCH) { std::lock_guard<std::mutex> lk(gRouteMu); gRoute.map[ch] = SpkIndex(QueryVal(query, "s")); }
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/route") {   // s = sweep speaker, r = reference speaker / none / same, ch = 0 or 1
            std::lock_guard<std::mutex> lk(gRouteMu);
            std::string s = QueryVal(query, "s"), r = QueryVal(query, "r"), ch = QueryVal(query, "ch");
            if (!s.empty()) gRoute.sweep = SpkIndex(s);
            if (!r.empty()) gRoute.ref = r == "same" ? -2 : (r == "none" ? -1 : SpkIndex(r));
            if (!ch.empty()) gRoute.sweepCh = ch == "1" ? 1 : 0;
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/test") {    // id = speaker for test noise, or off
            std::lock_guard<std::mutex> lk(gRouteMu);
            gRoute.test = SpkIndex(QueryVal(query, "id"));
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/spk") {     // id, obj = 0/1, x, y, z
            int i = SpkIndex(QueryVal(query, "id"));
            if (i >= 0) {
                std::lock_guard<std::mutex> lk(gRouteMu);
                std::string o = QueryVal(query, "obj"), x = QueryVal(query, "x"), y = QueryVal(query, "y"), z = QueryVal(query, "z");
                if (!o.empty()) gRoute.useObj[i] = o == "1" || SPK[i].fixed == AudioObjectType_None;
                if (!x.empty()) gRoute.pos[i][0] = (float)atof(x.c_str());
                if (!y.empty()) gRoute.pos[i][1] = (float)atof(y.c_str());
                if (!z.empty()) gRoute.pos[i][2] = (float)atof(z.c_str());
            }
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/devices") {
            std::string w; { std::lock_guard<std::mutex> lk(gCapMu); w = gCapWant; }
            Reply(c, "200 OK", "application/json", "{\"chosen\":\"" + JsonEsc(w) + "\",\"list\":" + CaptureDevicesJson() + "}");
        } else if (path == "/capdev") {
            { std::lock_guard<std::mutex> lk(gCapMu); gCapWant = QueryVal(query, "name"); }
            SaveSettings(); ++gCapGen;
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/log") {
            std::string t; { std::lock_guard<std::mutex> lk(gLogMu); t = gLogText; }
            gSeen = gIssues.load();
            Reply(c, "200 OK", "application/json", "{\"path\":\"" + JsonEsc(gLogPath) + "\",\"text\":\"" + JsonEsc(t) + "\"}");
        } else if (path == "/openlog") {
            ShellExecuteA(nullptr, "open", gLogPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/bye") {     // page closed (or reloaded): stop the test noise; the app quits if no page comes back within a few seconds
            { std::lock_guard<std::mutex> lk(gRouteMu); gRoute.test = -1; }
            gByeAt = GetTickCount64();
            Reply(c, "200 OK", "text/plain", "ok");
        } else if (path == "/quit") {
            Reply(c, "200 OK", "text/plain", "ok"); closesocket(c);
            Log(0, "Quit from the page.");
            ExitProcess(0);
        } else {
            Reply(c, "404 Not Found", "text/plain", "not found");
        }
        closesocket(c);
    }
}

int main() {
    HANDLE once = CreateMutexA(nullptr, TRUE, "CSOAtmosCalibrationSweeps_single_instance");
    const std::string url = "http://localhost:" + std::to_string(PORT);
    if (GetLastError() == ERROR_ALREADY_EXISTS) { ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0; }
    (void)once;
    InitState();
    InitLog();
    Log(0, "CSO Atmos Calibration Sweeps started. Log file: %s", gLogPath.c_str());
    LoadSettings();
    std::thread(HttpServer).detach();
    std::thread(CaptureLoop).detach();
    std::thread([]() {
        int k = 0;
        while (true) {
            Sleep(500);
            if (k++ % 10 == 0) CheckOthers();
            ULONGLONG t = gByeAt.load();   // set when a tab closes; any request from a page (a reload, another open tab) clears it
            if (t && GetTickCount64() - t > BYE_QUIT_MS) { Log(0, "The page was closed: app quit."); ExitProcess(0); }
            ULONGLONG lr = gLastReq.load();   // safety net when the closing tab couldn't say bye (whole browser closed, PC asleep)
            if (lr && GetTickCount64() - lr > QUIT_AFTER_MS) { Log(0, "No page for 30 minutes: app quit."); ExitProcess(0); }
        }
    }).detach();
    Log(0, "Page: %s", url.c_str());
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    AudioMain();
    return 0;
}
