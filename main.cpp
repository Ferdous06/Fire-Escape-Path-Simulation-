#include <GL/glut.h>
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <cstdint>
#endif
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <vector>

#define H12 GLUT_BITMAP_HELVETICA_12
#define H18 GLUT_BITMAP_HELVETICA_18
#define H10 GLUT_BITMAP_HELVETICA_10

// ---------------- window & global state ----------------
int   winW = 800, winH = 650;
bool  fireOn = false;               // agun lagse kina
float fx = 160, fy = 470, fr = 0;   // agun er kendro (fx,fy) ar radius fr
int   fireRoom = 4;                 // kon ghore agun lagbe (1-6)
int   frame = 0;                    // animation frame
int   tFire = 0;                    // agun lagar por koyta step gelo (1 step = 0.05 s)
float alarmAngle = 0;
int   alarmLevel = 0;               // 0=bondho, 1=agun dhora poreche, 2=manush bipode
int   alarmStart = -1;
int   truckDepartStep = -1;
int   scene = 1;                    // 1..7
bool  paused = false;
int   simSpeed = 1;
bool  soundOn = true;
bool  extinguishing = false, done = false;
int   tAllOut = -1, tOut = -1;
int   leftOut = 0, rightOut = 0, rescuedCount = 0;
bool  manualLeftBlocked = false;
bool  manualRightBlocked = false;
bool  resultSaved = false;

// new visual toggles
bool  showGrid = false;             // G key: coordinate/layout reference grid
bool  showHazardOverlay = true;     // B key: highlight danger radius & blocked paths
int   roomHighlightTimer = 0;       // highlights room when 1-6 is pressed pre-fire

// two-mode comparison (T key)
bool  compareMode = false;
int   comparePhase = 0;             // 0=off, 1=running smart, 2=running naive, 3=showing comparison
bool  naiveRouting = false;         // false=smart route, true=ignore fire/block (nearest exit)
int   smartSafe = 0, smartTrapped = 0;
float smartTime = 0.0f;
int   naiveSafe = 0, naiveTrapped = 0;
float naiveTime = 0.0f;

// fire engine & ladder
int   truckMode = 0;                // 0=ashe ni, 1=ashche, 2=pouche gese
float truckX = 900, parkX = 190;
int   arriveStep = 0;
float ladderExtend = 0.0f;          // 0.0 .. 1.0 ladder extension
int   rescueCooldown = 0;

// smoke detector
const int ND = 8;
float detX[ND] = { 160, 400, 640, 160, 400, 640, 250, 560 };
float detY[ND] = { 250, 250, 250, 520, 520, 520, 320, 320 };
const float DET_R = 70;
bool  detOn[ND];

float roomFX[6] = { 150, 400, 640, 160, 400, 640 };
float roomFY[6] = { 210, 215, 210, 470, 480, 470 };
float roomSpread[6] = { 0.55f, 0.65f, 0.55f, 0.75f, 0.60f, 0.70f };

// ---------------- manush (people) ----------------
// state: 0=idle, 1=walking, 2=escaped, 3=trapped, 4=climbing down ladder
struct Person { float x, y, speed; int state; int wp; };
const int N = 16;
Person people[N];
int escaped = 0, trapped = 0, danger = 0;

void getLadderTop(float& lx, float& ly)
{
    float extLen = 82.0f + ladderExtend * 38.0f;
    lx = truckX - 22.0f + extLen * 0.92f;
    ly = 62.0f + 28.0f + ladderExtend * 26.0f;
}

void initPeople()
{
    float px[N] = {
        150,  90, 390, 630, 700, 230, 400, 620,
        120, 200, 340, 450, 580, 680, 180, 500
    };
    float py[N] = {
        220, 160, 200, 200, 160, 440, 470, 460,
        240, 180, 230, 170, 220, 230, 490, 430
    };
    float sp[N] = {
        2.4f, 2.4f, 2.4f, 2.4f, 2.4f, 2.4f, 1.3f, 2.4f,
        2.1f, 2.5f, 2.0f, 2.3f, 2.2f, 2.6f, 1.7f, 2.2f
    };
    for (int i = 0; i < N; i++)
    {
        people[i].x = px[i]; people[i].y = py[i];
        people[i].speed = sp[i]; people[i].state = 0; people[i].wp = 1;
    }
    escaped = 0; trapped = 0; danger = 0; rescuedCount = 0;
}

// ---------------- small helpers ----------------
void drawQuad(float x0, float y0, float x1, float y1)
{
    glBegin(GL_QUADS);
    glVertex2f(x0, y0); glVertex2f(x1, y0);
    glVertex2f(x1, y1); glVertex2f(x0, y1);
    glEnd();
}

void drawText(float x, float y, const char* s, void* font = H12)
{
    glRasterPos2f(x, y);
    for (; *s; s++) glutBitmapCharacter(font, *s);
}

#ifdef _WIN32
enum SoundKind { SND_NONE = 0, SND_ALARM_LOW = 1, SND_ALARM_HIGH = 2, SND_SIREN = 3 };

struct ToneSeg { float freqStart; float freqEnd; float sec; float amp; };

static void writeLe32(std::vector<unsigned char>& out, uint32_t v)
{
    out.push_back((unsigned char)(v & 0xFF));
    out.push_back((unsigned char)((v >> 8) & 0xFF));
    out.push_back((unsigned char)((v >> 16) & 0xFF));
    out.push_back((unsigned char)((v >> 24) & 0xFF));
}

static void writeLe16(std::vector<unsigned char>& out, uint16_t v)
{
    out.push_back((unsigned char)(v & 0xFF));
    out.push_back((unsigned char)((v >> 8) & 0xFF));
}

static void appendFourCc(std::vector<unsigned char>& out, const char tag[4])
{
    for (int i = 0; i < 4; i++) out.push_back((unsigned char)tag[i]);
}

static std::vector<unsigned char> buildWav16(const ToneSeg* segs, int segCount)
{
    const uint32_t sampleRate = 22050;
    const uint16_t channels = 1;
    const uint16_t bitsPerSample = 16;

    std::vector<int16_t> pcm;
    float phase = 0.0f;
    const float twoPi = 6.2831853f;

    for (int s = 0; s < segCount; s++)
    {
        int nSamples = (int)(segs[s].sec * sampleRate);
        for (int i = 0; i < nSamples; i++)
        {
            float t = (nSamples > 1) ? ((float)i / (float)(nSamples - 1)) : 0.0f;
            float freq = segs[s].freqStart + (segs[s].freqEnd - segs[s].freqStart) * t;

            float env = 1.0f;
            int fade = sampleRate / 250;
            if (fade < 1) fade = 1;
            if (i < fade) env = (float)i / (float)fade;
            else if (i > nSamples - fade) env = (float)(nSamples - i) / (float)fade;

            float wave = sinf(phase);
            float sampleF = wave * segs[s].amp * env;
            if (sampleF > 1.0f) sampleF = 1.0f;
            if (sampleF < -1.0f) sampleF = -1.0f;

            pcm.push_back((int16_t)(sampleF * 32767.0f));

            phase += twoPi * freq / (float)sampleRate;
            if (phase >= twoPi) phase -= twoPi;
        }
    }

    uint32_t dataSize = (uint32_t)(pcm.size() * sizeof(int16_t));
    uint32_t riffSize = 36 + dataSize;
    std::vector<unsigned char> wav;
    wav.reserve(44 + dataSize);

    appendFourCc(wav, "RIFF");
    writeLe32(wav, riffSize);
    appendFourCc(wav, "WAVE");

    appendFourCc(wav, "fmt ");
    writeLe32(wav, 16);
    writeLe16(wav, 1);
    writeLe16(wav, channels);
    writeLe32(wav, sampleRate);
    writeLe32(wav, sampleRate * channels * (bitsPerSample / 8));
    writeLe16(wav, channels * (bitsPerSample / 8));
    writeLe16(wav, bitsPerSample);

    appendFourCc(wav, "data");
    writeLe32(wav, dataSize);
    const unsigned char* raw = reinterpret_cast<const unsigned char*>(pcm.data());
    for (uint32_t i = 0; i < dataSize; i++) wav.push_back(raw[i]);
    return wav;
}

static std::vector<unsigned char> wavAlarmLow;
static std::vector<unsigned char> wavAlarmHigh;
static std::vector<unsigned char> wavSiren;
static bool wavReady = false;

static void initWavs()
{
    if (wavReady) return;
    ToneSeg lowSegs[3] = {
        { 1100.0f, 1100.0f, 0.12f, 0.98f },
        { 0.0f,    0.0f,    0.05f, 0.0f  },
        { 1480.0f, 1480.0f, 0.12f, 0.98f }
    };
    ToneSeg highSegs[5] = {
        { 1920.0f, 1920.0f, 0.08f, 1.00f },
        { 0.0f,    0.0f,    0.03f, 0.0f  },
        { 1520.0f, 1520.0f, 0.08f, 1.00f },
        { 0.0f,    0.0f,    0.03f, 0.0f  },
        { 1920.0f, 1920.0f, 0.08f, 1.00f }
    };
    ToneSeg sirenSegs[2] = {
        { 480.0f,  1320.0f, 0.28f, 1.00f },
        { 1320.0f, 500.0f,  0.28f, 1.00f }
    };

    wavAlarmLow  = buildWav16(lowSegs, 3);
    wavAlarmHigh = buildWav16(highSegs, 5);
    wavSiren     = buildWav16(sirenSegs, 2);
    wavReady = true;
}

volatile LONG desiredSound = SND_NONE;
volatile LONG isPlayingSound = 0;
HANDLE hAudioThread = NULL;

DWORD WINAPI audioWorkerProc(LPVOID)
{
    initWavs();
    while (true)
    {
        if (!soundOn || !fireOn || done || paused)
        {
            desiredSound = SND_NONE;
            PlaySoundA(NULL, NULL, 0);
            isPlayingSound = 0;
            Sleep(25);
            continue;
        }

        LONG k = InterlockedExchange(&desiredSound, SND_NONE);
        if (k == SND_NONE)
        {
            Sleep(20);
            continue;
        }

        const std::vector<unsigned char>* buf = NULL;
        if (k == SND_ALARM_LOW) buf = &wavAlarmLow;
        else if (k == SND_ALARM_HIGH) buf = &wavAlarmHigh;
        else if (k == SND_SIREN) buf = &wavSiren;

        if (buf && !buf->empty() && soundOn && fireOn && !done && !paused)
        {
            isPlayingSound = 1;
            PlaySoundA((LPCSTR)&(*buf)[0], NULL, SND_MEMORY | SND_SYNC);
            isPlayingSound = 0;
        }
    }
    return 0;
}
#endif

void stopAllSound()
{
#ifdef _WIN32
    desiredSound = SND_NONE;
    PlaySoundA(NULL, NULL, 0);
    isPlayingSound = 0;
#endif
}

void triggerSound(int kind)
{
#ifdef _WIN32
    if (!soundOn || !fireOn || done || paused) return;
    if (!hAudioThread)
    {
        hAudioThread = CreateThread(NULL, 0, audioWorkerProc, NULL, 0, NULL);
    }
    if (isPlayingSound == 0)
    {
        InterlockedExchange(&desiredSound, kind);
    }
#endif
}

void setFireRoom(int r)
{
    if (r < 1 || r > 6) return;
    fireRoom = r;
    fx = roomFX[r - 1];
    fy = roomFY[r - 1];
    roomHighlightTimer = 35;
    printf("[ROOM] Selected Room %d at (%.0f, %.0f), spread=%.2f\n", fireRoom, fx, fy, roomSpread[fireRoom - 1]);
}

// ---------------- save results to results.txt ----------------
void saveResultsToFile()
{
    if (resultSaved) return;
    FILE* fp = fopen("results.txt", "a");
    if (!fp)
    {
        printf("[WARN] Could not open results.txt for writing.\n");
        return;
    }

    time_t now = time(NULL);
    char timeBuf[64] = "N/A";
    if (now != (time_t)-1)
    {
        struct tm* tmInfo = localtime(&now);
        if (tmInfo) strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", tmInfo);
    }

    float allOutSec = (tAllOut >= 0) ? (tAllOut * 0.05f) : -1.0f;
    float fireOutSec = (tOut >= 0) ? (tOut * 0.05f) : (tFire * 0.05f);

    if (compareMode && comparePhase == 3)
    {
        fprintf(fp,
            "[%s] COMPARE | Room=%d | SmartSafe=%d/%d (Trapped=%d, Time=%.1fs) | NaiveSafe=%d/%d (Trapped=%d, Time=%.1fs)\n",
            timeBuf, fireRoom, smartSafe, N, smartTrapped, smartTime, naiveSafe, N, naiveTrapped, naiveTime);
    }
    else
    {
        fprintf(fp,
            "[%s] Mode=%s | Room=%d | Safe=%d/%d | Rescued=%d | Trapped=%d | AllOut=%.1fs | FireOut=%.1fs | Left=%d Right=%d\n",
            timeBuf, naiveRouting ? "NAIVE" : "SMART", fireRoom, escaped, N, rescuedCount, trapped,
            allOutSec, fireOutSec, leftOut, rightOut);
    }

    fclose(fp);
    resultSaved = true;
    printf("[LOG] Results appended to results.txt\n");
}

// ---------------- algorithms ----------------
bool inFire(int x, int y)
{
    float dx = x - fx, dy = y - fy;
    return fireOn && !done && fr > 0 && (dx * dx + dy * dy < fr * fr);
}

// BRESENHAM LINE
bool bresenham(int x0, int y0, int x1, int y1, bool draw)
{
    bool hit = false;
    int dx = abs(x1 - x0), dy = -abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1, sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    while (true)
    {
        if (draw) glVertex2i(x0, y0);
        if (inFire(x0, y0)) hit = true;
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    return hit;
}

// MIDPOINT CIRCLE
void midpointCircle(int cx, int cy, int r)
{
    int x = 0, y = r, d = 1 - r;
    while (x <= y)
    {
        glVertex2i(cx + x, cy + y); glVertex2i(cx - x, cy + y);
        glVertex2i(cx + x, cy - y); glVertex2i(cx - x, cy - y);
        glVertex2i(cx + y, cy + x); glVertex2i(cx - y, cy + x);
        glVertex2i(cx + y, cy - x); glVertex2i(cx - y, cy - x);
        if (d < 0) d += 2 * x + 3;
        else { d += 2 * (x - y) + 5; y--; }
        x++;
    }
}

// POLYNOMIAL CIRCLE
void polyCircle(int cx, int cy, int r)
{
    for (int x = -r; x <= r; x++)
    {
        int y = (int)sqrt((double)(r * r - x * x));
        glVertex2i(cx + x, cy + y);
        glVertex2i(cx + x, cy - y);
    }
}

// TRIGONOMETRIC CIRCLE
void trigCircle(float cx, float cy, float r)
{
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(cx, cy);
    for (int a = 0; a <= 360; a += 5)
    {
        float t = a * 3.14159f / 180.0f;
        glVertex2f(cx + r * cos(t), cy + r * sin(t));
    }
    glEnd();
}

// ---------------- building & overlays ----------------
void drawFloor()
{
    glColor3f(0.82f, 0.88f, 0.93f); drawQuad(40, 120, 760, 560);
    glColor3f(0.90f, 0.88f, 0.80f); drawQuad(40, 300, 760, 380);
    glColor3f(0.65f, 0.45f, 0.25f);
    drawQuad(120, 296, 180, 304); drawQuad(360, 296, 420, 304); drawQuad(600, 296, 660, 304);
    drawQuad(120, 376, 180, 384); drawQuad(360, 376, 420, 384); drawQuad(600, 376, 660, 384);

    if (!fireOn && roomHighlightTimer > 0)
    {
        float rx0 = 40.0f, rx1 = 280.0f, ry0 = 380.0f, ry1 = 560.0f;
        if (fireRoom == 1)      { rx0 = 40;  rx1 = 280; ry0 = 120; ry1 = 300; }
        else if (fireRoom == 2) { rx0 = 280; rx1 = 520; ry0 = 120; ry1 = 300; }
        else if (fireRoom == 3) { rx0 = 520; rx1 = 760; ry0 = 120; ry1 = 300; }
        else if (fireRoom == 4) { rx0 = 40;  rx1 = 280; ry0 = 380; ry1 = 560; }
        else if (fireRoom == 5) { rx0 = 280; rx1 = 520; ry0 = 380; ry1 = 560; }
        else if (fireRoom == 6) { rx0 = 520; rx1 = 760; ry0 = 380; ry1 = 560; }

        if ((frame / 3) % 2 == 0)
            glColor4f(1.0f, 0.45f, 0.10f, 0.25f);
        else
            glColor4f(1.0f, 0.75f, 0.20f, 0.14f);
        drawQuad(rx0, ry0, rx1, ry1);
    }

    if (showGrid)
    {
        glColor4f(0.25f, 0.35f, 0.50f, 0.22f);
        glPointSize(1.5f);
        glBegin(GL_POINTS);
        for (int gx = 80; gx <= 720; gx += 40)
            bresenham(gx, 120, gx, 560, true);
        for (int gy = 160; gy <= 520; gy += 40)
            bresenham(40, gy, 760, gy, true);
        glEnd();
    }
}

void drawLabels()
{
    glColor3f(0.1f, 0.1f, 0.2f);
    drawText(60, 280, "Room 1");  drawText(300, 280, "Room 2");  drawText(540, 280, "Room 3");
    drawText(60, 540, "Room 4");  drawText(300, 540, "Room 5");  drawText(540, 540, "Room 6");
    drawText(330, 300, "CORRIDOR");

    if (!fireOn)
    {
        char tag[48];
        sprintf(tag, "Target: Room %d", fireRoom);
        glColor3f(0.65f, 0.15f, 0.05f);
        drawText(655, 540, tag);
    }
}

void drawWalls()
{
    glColor3f(0.2f, 0.2f, 0.25f);
    glPointSize(6);
    glBegin(GL_POINTS);
    bresenham(40, 120, 760, 120, true);
    bresenham(40, 560, 760, 560, true);
    bresenham(40, 120, 40, 300, true);    bresenham(40, 380, 40, 560, true);
    bresenham(760, 120, 760, 300, true);  bresenham(760, 380, 760, 560, true);
    bresenham(40, 300, 120, 300, true);   bresenham(180, 300, 360, 300, true);
    bresenham(420, 300, 600, 300, true);  bresenham(660, 300, 760, 300, true);
    bresenham(40, 380, 120, 380, true);   bresenham(180, 380, 360, 380, true);
    bresenham(420, 380, 600, 380, true);  bresenham(660, 380, 760, 380, true);
    bresenham(280, 120, 280, 300, true);  bresenham(520, 120, 520, 300, true);
    bresenham(280, 380, 280, 560, true);  bresenham(520, 380, 520, 560, true);
    glEnd();
}

void drawExits()
{
    if (manualLeftBlocked) glColor3f(0.85f, 0.1f, 0.1f);
    else                   glColor3f(0.0f, 0.65f, 0.25f);
    glPointSize(3);
    glBegin(GL_POINTS);
    polyCircle(60, 340, 22);
    glEnd();
    drawText(46, 336, manualLeftBlocked ? "BLK" : "EXIT");

    if (manualRightBlocked) glColor3f(0.85f, 0.1f, 0.1f);
    else                    glColor3f(0.0f, 0.65f, 0.25f);
    glBegin(GL_POINTS);
    polyCircle(740, 340, 22);
    glEnd();
    drawText(726, 336, manualRightBlocked ? "BLK" : "EXIT");
}

void drawRoad()
{
    glColor3f(0.25f, 0.25f, 0.28f);
    drawQuad(0, 0, 800, 116);
    glColor3f(0.9f, 0.9f, 0.9f);
    glPointSize(2);
    glBegin(GL_POINTS);
    for (int x = 0; x < 800; x += 40) bresenham(x, 14, x + 20, 14, true);
    glEnd();
}

// ---------------- route (escape path) ----------------
void buildRoute(float x, float y, int side, int rx[4], int ry[4])
{
    int exitX = (side == 0) ? 80 : 720;
    int doorX = (x < 280) ? 150 : ((x < 520) ? 390 : 630);
    rx[0] = (int)x; ry[0] = (int)y;
    if (y > 300 && y < 380)
    {
        rx[1] = (int)x; ry[1] = 340;
        rx[2] = exitX;  ry[2] = 340;
        rx[3] = exitX;  ry[3] = 340;
    }
    else
    {
        rx[1] = doorX; ry[1] = (int)y;
        rx[2] = doorX; ry[2] = 340;
        rx[3] = exitX; ry[3] = 340;
    }
}

float routeLen(int rx[4], int ry[4])
{
    float s = 0;
    for (int i = 0; i < 3; i++) s += abs(rx[i + 1] - rx[i]) + abs(ry[i + 1] - ry[i]);
    return s;
}

bool routeBlocked(int rx[4], int ry[4], int side)
{
    if (naiveRouting) return false;
    if (side == 0 && manualLeftBlocked) return true;
    if (side == 1 && manualRightBlocked) return true;
    for (int i = 0; i < 3; i++)
        if (bresenham(rx[i], ry[i], rx[i + 1], ry[i + 1], false)) return true;
    return false;
}

int chooseRoute(const Person& p, int rx[4], int ry[4])
{
    int ax[4], ay[4], bx[4], by[4];
    buildRoute(p.x, p.y, 0, ax, ay);
    buildRoute(p.x, p.y, 1, bx, by);
    float l0 = routeLen(ax, ay), l1 = routeLen(bx, by);

    if (naiveRouting)
    {
        int side = (l0 <= l1) ? 0 : 1;
        for (int i = 0; i < 4; i++)
        {
            rx[i] = (side == 0) ? ax[i] : bx[i];
            ry[i] = (side == 0) ? ay[i] : by[i];
        }
        return side;
    }

    bool bl0 = routeBlocked(ax, ay, 0), bl1 = routeBlocked(bx, by, 1);
    int side;
    if (!bl0 && (bl1 || l0 <= l1)) side = 0;
    else if (!bl1) side = 1;
    else side = -1;

    bool useLeft = (side == 0) || (side == -1 && l0 <= l1);
    for (int i = 0; i < 4; i++)
    {
        rx[i] = useLeft ? ax[i] : bx[i];
        ry[i] = useLeft ? ay[i] : by[i];
    }
    return side;
}

void updatePeople()
{
    escaped = 0; trapped = 0; danger = 0;
    if (rescueCooldown > 0) rescueCooldown--;

    float topX = 0.0f, topY = 0.0f;
    float groundX = parkX + 18.0f, groundY = 62.0f;
    if (truckMode == 2 && ladderExtend > 0.4f) getLadderTop(topX, topY);

    for (int i = 0; i < N; i++)
    {
        Person &p = people[i];
        if (p.state == 2) { escaped++; continue; }

        if (p.state == 4)
        {
            if (truckMode != 2 || ladderExtend <= 0.4f)
            {
                p.state = 3;
                trapped++;
                continue;
            }

            float dx = groundX - p.x;
            float dy = groundY - p.y;
            float dist = sqrtf(dx * dx + dy * dy);
            float climbSp = 3.2f;

            if (dist <= climbSp || p.y <= groundY + 2.0f)
            {
                p.x = groundX;
                p.y = groundY;
                p.state = 2;
                escaped++;
                rescuedCount++;
                printf("[RESCUE] Person #%d climbed down ladder safely!\n", i + 1);
                continue;
            }
            else
            {
                p.x += (dx / dist) * climbSp;
                p.y += (dy / dist) * climbSp;
                continue;
            }
        }

        int rx[4], ry[4];
        int side = chooseRoute(p, rx, ry);
        if (side == -1)
        {
            if (truckMode == 2 && ladderExtend > 0.4f && rescueCooldown == 0)
            {
                p.x = topX;
                p.y = topY;
                p.state = 4;
                rescueCooldown = 14;
                printf("[LADDER] Person #%d started climbing down rescue ladder!\n", i + 1);
                continue;
            }
            p.state = 3;
            trapped++;
        }
        else
        {
            p.state = 1;
            int targetIdx = 1;
            while (targetIdx < 3)
            {
                float wx = (float)rx[targetIdx] - p.x;
                float wy = (float)ry[targetIdx] - p.y;
                if (sqrt(wx * wx + wy * wy) >= 3.0f) break;
                targetIdx++;
            }
            p.wp = targetIdx;

            float dx = (float)rx[p.wp] - p.x;
            float dy = (float)ry[p.wp] - p.y;
            float d = sqrt(dx * dx + dy * dy);
            if (d <= p.speed) { p.x = (float)rx[p.wp]; p.y = (float)ry[p.wp]; }
            else if (d > 0.001f) { p.x += dx / d * p.speed; p.y += dy / d * p.speed; }

            if (fabs(p.y - 340.0f) < 6.0f &&
                ((p.x <= 90.0f && !manualLeftBlocked) || (p.x >= 710.0f && !manualRightBlocked)))
            {
                p.state = 2; escaped++;
                if (p.x <= 90.0f) leftOut++; else rightOut++;
                continue;
            }
        }

        float fdx = p.x - fx, fdy = p.y - fy;
        if (fireOn && !done && fr > 0 && sqrt(fdx * fdx + fdy * fdy) < fr + 40) danger++;
    }
}

void drawExitStatus()
{
    bool l = manualLeftBlocked || bresenham(390, 340, 80, 340, false);
    bool r = manualRightBlocked || bresenham(390, 340, 720, 340, false);
    if (l) { glColor3f(0.85f, 0.1f, 0.1f); drawText(100, 356, "LEFT EXIT: BLOCKED"); }
    else   { glColor3f(0.0f, 0.5f, 0.2f);  drawText(100, 356, "LEFT EXIT: SAFE"); }
    if (r) { glColor3f(0.85f, 0.1f, 0.1f); drawText(570, 356, "RIGHT EXIT: BLOCKED"); }
    else   { glColor3f(0.0f, 0.5f, 0.2f);  drawText(570, 356, "RIGHT EXIT: SAFE"); }
}

void drawRoutes()
{
    glPointSize(2);
    for (int i = 0; i < N; i++)
    {
        if (people[i].state == 2 || people[i].state == 4) continue;
        int rx[4], ry[4];
        int side = chooseRoute(people[i], rx, ry);
        if (side == -1) glColor3f(0.85f, 0.1f, 0.1f);
        else            glColor3f(0.0f, 0.65f, 0.2f);
        glBegin(GL_POINTS);
        for (int k = 0; k < 3; k++) bresenham(rx[k], ry[k], rx[k + 1], ry[k + 1], true);
        glEnd();
    }
}

void drawPerson(int x, int y, float r, float g, float b, bool walking)
{
    float bob = walking ? (1.5f * fabsf(sinf(frame * 0.45f))) : 0.0f;
    glColor3f(0.95f, 0.75f, 0.6f);  trigCircle((float)x, y + 14.0f + bob, 6.0f);
    glColor3f(r, g, b);             drawQuad((float)x - 6, y - 6.0f + bob, (float)x + 6, y + 8.0f + bob);
    glColor3f(0.1f, 0.1f, 0.1f);
    glPointSize(3);
    glBegin(GL_POINTS);
    bresenham(x - 3, y - 6, x - 3, y - 16, true);
    bresenham(x + 3, y - 6, x + 3, y - 16, true);
    glEnd();
}

void drawPeople()
{
    float cr[6] = { 0.10f, 0.60f, 0.10f, 0.85f, 0.15f, 0.55f };
    float cg[6] = { 0.30f, 0.20f, 0.60f, 0.45f, 0.65f, 0.25f };
    float cb[6] = { 0.80f, 0.70f, 0.40f, 0.20f, 0.75f, 0.80f };
    for (int i = 0; i < N; i++)
    {
        Person &p = people[i];
        if (p.state == 2) continue;
        if (p.state == 3)
        {
            drawPerson((int)p.x, (int)p.y, 0.9f, 0.1f, 0.1f, false);
            drawText(p.x - 14, p.y + 24, "TRAPPED", H10);
        }
        else if (p.state == 4)
        {
            drawPerson((int)p.x, (int)p.y, 0.15f, 0.75f, 0.95f, true);
            glColor3f(0.4f, 0.9f, 1.0f);
            drawText(p.x - 14, p.y + 24, "LADDER", H10);
        }
        else
        {
            drawPerson((int)p.x, (int)p.y, cr[i % 6], cg[i % 6], cb[i % 6], p.state == 1);
        }

        float fdx = p.x - fx, fdy = p.y - fy;
        if (fireOn && !done && fr > 0 && sqrt(fdx * fdx + fdy * fdy) < fr + 40)
        {
            glColor3f(1.0f, 0.0f, 0.0f);
            glPointSize(2);
            glBegin(GL_POINTS);
            midpointCircle((int)p.x, (int)p.y, 20);
            glEnd();
        }
    }
}

// ---------------- fire, smoke detector, alarm ----------------
void drawFire()
{
    if (!fireOn || done || fr <= 0) return;

    if (showHazardOverlay)
    {
        glColor4f(1.0f, 0.20f, 0.10f, 0.12f);
        trigCircle(fx, fy, fr + 40.0f);
        glColor3f(0.95f, 0.25f, 0.15f);
        glPointSize(1.5f);
        glBegin(GL_POINTS);
        midpointCircle((int)fx, (int)fy, (int)(fr + 40.0f));
        glEnd();
    }

    float r = fr * (1.0f + 0.04f * sinf(frame * 0.5f));
    glColor4f(0.3f, 0.3f, 0.3f, 0.30f);   trigCircle(fx, fy, r * 1.3f);
    glColor4f(1.0f, 0.45f, 0.05f, 0.45f); trigCircle(fx, fy, r);
    glColor4f(1.0f, 0.8f, 0.1f, 0.6f);    trigCircle(fx, fy, r * 0.55f);
    glPointSize(3);
    glColor3f(0.7f, 0.1f, 0.0f);
    glBegin(GL_POINTS); midpointCircle((int)fx, (int)fy, (int)r); glEnd();
    glColor3f(1.0f, 1.0f, 0.6f);
    glBegin(GL_POINTS); polyCircle((int)fx, (int)fy, (int)(r * 0.2f)); glEnd();
}

void drawDetectors()
{
    for (int i = 0; i < ND; i++)
    {
        bool on = fireOn && !done && detOn[i];
        if (on) glColor4f(1.0f, 0.1f, 0.1f, 0.9f);
        else    glColor4f(0.4f, 0.4f, 0.5f, 0.5f);
        glPointSize(1);
        glBegin(GL_POINTS); midpointCircle((int)detX[i], (int)detY[i], (int)DET_R); glEnd();
        if (on && (frame / 4) % 2 == 0) glColor3f(1.0f, 0.1f, 0.1f);
        else                            glColor3f(0.3f, 0.3f, 0.35f);
        trigCircle(detX[i], detY[i], 6);
    }
}

void updateAlarm()
{
    if (!fireOn || done || fr <= 0)
    {
        for (int i = 0; i < ND; i++) detOn[i] = false;
        alarmLevel = 0;
        return;
    }

    bool any = false;
    for (int i = 0; i < ND; i++)
    {
        float dx = detX[i] - fx, dy = detY[i] - fy;
        detOn[i] = (sqrt(dx * dx + dy * dy) - fr < DET_R);
        if (detOn[i]) any = true;
    }
    if (any)
    {
        alarmLevel = (danger > 0) ? 2 : 1;
        if (alarmStart < 0)
        {
            alarmStart = tFire;
            printf("[EVENT] Fire alarm triggered at %.1fs (Level %d)\n", tFire * 0.05f, alarmLevel);
        }
    }
    else alarmLevel = 0;
}

void drawAlarm()
{
    float cx = 480, cy = 360;
    glColor3f(0.3f, 0.3f, 0.3f);  trigCircle(cx, cy, 14);
    if (alarmLevel == 0) { glColor3f(0.55f, 0.55f, 0.55f); trigCircle(cx, cy, 9); return; }
    if ((frame / 5) % 2 == 0) glColor3f(1.0f, 0.0f, 0.0f);
    else                      glColor3f(0.5f, 0.0f, 0.0f);
    trigCircle(cx, cy, 9);
    glPushMatrix();
    glTranslatef(cx, cy, 0);
    glRotatef(alarmAngle, 0, 0, 1);
    glColor4f(1.0f, 0.9f, 0.2f, 0.55f);
    glBegin(GL_TRIANGLES);
    glVertex2f(0, 0); glVertex2f(40, -8);  glVertex2f(40, 8);
    glVertex2f(0, 0); glVertex2f(-40, 8);  glVertex2f(-40, -8);
    glEnd();
    glPopMatrix();
}

// ---------------- fire engine & ladder (detailed) ----------------
void drawTruck()
{
    if (truckMode == 0) return;

    float wheelSpin = -truckX * 4.5f;

    glPushMatrix();
    glTranslatef(truckX, 62, 0);

    glColor4f(0.0f, 0.0f, 0.0f, 0.38f);
    drawQuad(-72, -21, 68, -15);

    glColor3f(0.76f, 0.08f, 0.08f);
    drawQuad(-28, -16, 64, 24);
    glColor3f(0.90f, 0.14f, 0.12f);
    drawQuad(-28, 18, 64, 24);

    glColor3f(0.58f, 0.05f, 0.05f);
    drawQuad(-22, -10, 8, 12);
    drawQuad(14, -10, 42, 12);
    drawQuad(46, -10, 58, 12);

    glColor3f(0.98f, 0.96f, 0.90f);
    drawQuad(-68, 1, 64, 6);
    glColor3f(0.95f, 0.72f, 0.15f);
    drawQuad(-68, -1, 64, 1);

    glColor3f(0.82f, 0.10f, 0.09f);
    drawQuad(-68, -16, -28, 14);
    glColor3f(0.92f, 0.16f, 0.14f);
    drawQuad(-66, 12, -30, 16);

    glColor3f(0.14f, 0.24f, 0.34f);
    drawQuad(-62, 7, -34, 13);
    glColor4f(0.75f, 0.92f, 1.0f, 0.45f);
    glBegin(GL_TRIANGLES);
    glVertex2f(-59, 8); glVertex2f(-49, 13); glVertex2f(-44, 13);
    glVertex2f(-54, 8); glVertex2f(-59, 8); glVertex2f(-49, 13);
    glEnd();

    glColor3f(0.22f, 0.22f, 0.25f);
    drawQuad(-69, -11, -65, 4);
    glColor3f(0.82f, 0.85f, 0.88f);
    drawQuad(-71, -17, -65, -13);
    glColor3f(1.0f, 0.95f, 0.65f);
    drawQuad(-70, -9, -67, -5);

    float extLen = 82.0f + ladderExtend * 38.0f;
    float tipX = -22.0f + extLen * 0.92f;
    float tipY = 28.0f + ladderExtend * 26.0f;

    glColor3f(0.32f, 0.34f, 0.38f);
    drawQuad(-2, 24, 24, 29);

    glColor3f(0.88f, 0.90f, 0.94f);
    glPointSize(2.5f);
    glBegin(GL_POINTS);
    bresenham(-20, 28, (int)tipX, (int)tipY, true);
    bresenham(-20, 35, (int)tipX, (int)(tipY + 7.0f), true);

    int steps = 9 + (int)(ladderExtend * 4.0f);
    for (int s = 0; s <= steps; s++)
    {
        float t = (steps > 0) ? ((float)s / (float)steps) : 0.0f;
        int rx = (int)(-20.0f + t * (tipX + 20.0f));
        int ry0 = (int)(28.0f + t * (tipY - 28.0f));
        int ry1 = (int)(35.0f + t * (tipY + 7.0f - 35.0f));
        bresenham(rx, ry0, rx, ry1, true);
    }
    glEnd();

    glColor3f(0.75f, 0.78f, 0.82f);
    drawQuad(tipX - 4.0f, tipY - 1.0f, tipX + 6.0f, tipY + 8.0f);
    glColor3f(0.25f, 0.55f, 0.95f);
    drawQuad(tipX + 4.0f, tipY + 1.0f, tipX + 10.0f, tipY + 6.0f);

    float wheelXs[2] = { -47.0f, 38.0f };
    for (int w = 0; w < 2; w++)
    {
        float wx = wheelXs[w];
        float wy = -16.0f;

        glColor3f(0.08f, 0.08f, 0.10f);
        trigCircle(wx, wy, 10.5f);

        glColor3f(0.78f, 0.80f, 0.84f);
        trigCircle(wx, wy, 6.2f);

        glPushMatrix();
        glTranslatef(wx, wy, 0);
        glRotatef(wheelSpin, 0, 0, 1);
        glColor3f(0.20f, 0.22f, 0.26f);
        glPointSize(2.0f);
        glBegin(GL_POINTS);
        bresenham(-5, 0, 5, 0, true);
        bresenham(0, -5, 0, 5, true);
        bresenham(-4, -4, 4, 4, true);
        bresenham(-4, 4, 4, -4, true);
        glEnd();
        glPopMatrix();

        glColor3f(0.25f, 0.27f, 0.30f);
        trigCircle(wx, wy, 2.2f);
    }

    glPushMatrix();
    glTranslatef(-48.0f, 17.5f, 0);
    glRotatef(frame * 24.0f, 0, 0, 1);
    glColor4f(1.0f, 0.12f, 0.12f, 0.78f);
    glBegin(GL_TRIANGLES);
    glVertex2f(0, 0); glVertex2f(28.0f, -6.5f); glVertex2f(28.0f, 6.5f);
    glEnd();
    glColor4f(0.18f, 0.55f, 1.0f, 0.78f);
    glBegin(GL_TRIANGLES);
    glVertex2f(0, 0); glVertex2f(-28.0f, 6.5f); glVertex2f(-28.0f, -6.5f);
    glEnd();
    glPopMatrix();

    if ((frame / 4) % 2 == 0) glColor3f(1.0f, 0.25f, 0.25f);
    else                      glColor3f(0.35f, 0.75f, 1.0f);
    trigCircle(-48.0f, 17.5f, 4.2f);

    glPopMatrix();
}

void drawWater()
{
    if (!extinguishing || done || fr <= 0) return;

    float extLen = 82.0f + ladderExtend * 38.0f;
    float x0 = truckX - 22.0f + extLen * 0.92f + 8.0f;
    float y0 = 62.0f + 28.0f + ladderExtend * 26.0f + 3.0f;
    float x1 = fx, y1 = fy;
    float arcH = 75.0f;

    glColor4f(0.25f, 0.62f, 1.0f, 0.45f);
    glPointSize(3.0f);
    glBegin(GL_POINTS);
    for (float t = 0.0f; t <= 1.0f; t += 0.008f)
    {
        float px = x0 + (x1 - x0) * t;
        float py = y0 + (y1 - y0) * t + arcH * 4.0f * t * (1.0f - t);
        glVertex2f(px, py);
    }
    glEnd();

    for (int k = 0; k < 12; k++)
    {
        float t = fmodf(frame * 0.055f + k / 12.0f, 1.0f);
        float px = x0 + (x1 - x0) * t;
        float py = y0 + (y1 - y0) * t + arcH * 4.0f * t * (1.0f - t);
        float spread = t * 8.0f * sinf(frame * 0.8f + k * 1.7f);
        glColor4f(0.55f, 0.85f, 1.0f, 0.92f);
        trigCircle(px, py + spread * 0.5f, 3.6f * (1.0f - 0.35f * t));
    }

    float splashR = 10.0f + fmodf(frame * 3.5f, 26.0f);
    glColor4f(0.65f, 0.90f, 1.0f, 0.65f);
    glPointSize(2.0f);
    glBegin(GL_POINTS);
    midpointCircle((int)x1, (int)y1, (int)splashR);
    glEnd();
}

// ---------------- panel, result, comparison ----------------
const char* sceneText[8] = {
    "",
    "",
    "Scene 2: Fire detected - alarm on, nearest exit",
    "Scene 3: Fire spreads toward the exits",
    "Scene 4: Exit blocked - people use the other exit",
    "Scene 5: Fire engine arrived - people still leaving",
    "Scene 6: Everyone is out - fire engine puts out fire",
    "Scene 7: ALL CLEAR - fire is out"
};

void drawPanel()
{
    glColor3f(0.12f, 0.12f, 0.15f);
    drawQuad(0, 560, 800, 650);
    glColor3f(1, 1, 1);
    drawText(10, 632, "Fire Escape Path Simulation");
    if (alarmLevel > 0 && (frame / 8) % 2 == 0)
    {
        glColor3f(1.0f, 0.2f, 0.2f);
        drawText(260, 630, "!!! FIRE ALARM !!!", H18);
    }
    char buf[160];
    if (fireOn)
    {
        sprintf(buf, "Out %d/%d  Risk %d  Trapped %d  Rescued %d", escaped, N, danger, trapped, rescuedCount);
        glColor3f(0.9f, 0.9f, 0.9f);
        drawText(445, 632, buf);
        sprintf(buf, "%.1fs", tFire * 0.05f);
        drawText(745, 632, buf);
    }

    if (compareMode && comparePhase == 1)
    {
        sprintf(buf, "Compare [1/2 SMART ROUTE] - Room %d", fireRoom);
        glColor3f(0.4f, 0.9f, 1.0f);
    }
    else if (compareMode && comparePhase == 2)
    {
        sprintf(buf, "Compare [2/2 NAIVE NEAREST EXIT] - Room %d", fireRoom);
        glColor3f(1.0f, 0.55f, 0.35f);
    }
    else if (scene == 1)
    {
        sprintf(buf, "Scene 1: Normal building - SPACE or Click starts fire (Room %d)", fireRoom);
        glColor3f(1, 1, 1);
    }
    else
    {
        strcpy(buf, sceneText[scene]);
        if (scene <= 4) glColor3f(1.0f, 0.7f, 0.2f);
        else if (scene <= 6) glColor3f(0.4f, 0.85f, 1.0f);
        else glColor3f(0.3f, 1.0f, 0.4f);
    }
    drawText(10, 602, buf, H18);

    sprintf(buf, "x%d %s %s %s", simSpeed, paused ? "PAUSED" : "",
            showGrid ? "GRID" : "", showHazardOverlay ? "HZD" : "");
    glColor3f(0.9f, 0.9f, 0.5f);
    drawText(635, 604, buf);

    if (danger > 0 && fireOn && !done && (frame / 6) % 2 == 0)
    {
        glColor3f(1.0f, 0.3f, 0.3f);
        drawText(10, 574, "WARNING: people are close to the fire zone!", H18);
    }
    else
    {
        glColor3f(0.75f, 0.75f, 0.75f);
        drawText(10, 574, "SPACE/Click fire  1-6 room  L/K blk exit  B hazard  G grid  T compare  P pause  +/- spd  M snd  R reset", H10);
    }
}

void drawComparisonBox()
{
    glColor4f(0.0f, 0.0f, 0.0f, 0.86f);
    drawQuad(120, 200, 680, 470);
    glColor3f(0.4f, 0.9f, 1.0f);
    drawText(260, 440, "SMART vs NAIVE ROUTE COMPARISON", H18);

    char b[128];
    glColor3f(0.3f, 1.0f, 0.5f);
    sprintf(b, "SMART (Fire/Block Aware) : Safe %d/%d | Trapped %d | Time %.1fs",
            smartSafe, N, smartTrapped, smartTime);
    drawText(145, 390, b);

    glColor3f(1.0f, 0.55f, 0.35f);
    sprintf(b, "NAIVE (Nearest Exit Only): Safe %d/%d | Trapped %d | Time %.1fs",
            naiveSafe, N, naiveTrapped, naiveTime);
    drawText(145, 350, b);

    glColor3f(1.0f, 1.0f, 0.65f);
    int diffSafe = smartSafe - naiveSafe;
    int diffTrap = naiveTrapped - smartTrapped;
    sprintf(b, "Result: Smart saves %+d more people and avoids %+d trapped (saved to results.txt)",
            diffSafe, diffTrap);
    drawText(145, 300, b);

    glColor3f(0.85f, 0.85f, 0.9f);
    drawText(145, 235, "Press R to reset or T to run comparison again");
}

void drawResult()
{
    if (compareMode && comparePhase == 3)
    {
        drawComparisonBox();
        return;
    }
    if (scene != 7) return;
    glColor4f(0.0f, 0.0f, 0.0f, 0.78f);
    drawQuad(170, 230, 630, 450);
    glColor3f(0.3f, 1.0f, 0.4f);
    drawText(330, 420, "ALL CLEAR", H18);
    char b[110];
    glColor3f(1, 1, 1);
    sprintf(b, "People safe: %d / %d (Rescued via ladder: %d)", escaped, N, rescuedCount);
    drawText(200, 385, b);
    if (tAllOut >= 0) sprintf(b, "Everyone out in: %.1f s", tAllOut * 0.05f);
    else              sprintf(b, "Everyone out in: not all escaped (Trapped: %d)", trapped);
    drawText(200, 358, b);
    sprintf(b, "Fire put out at: %.1f s", tOut * 0.05f);
    drawText(200, 331, b);
    sprintf(b, "Left exit: %d people     Right exit: %d people", leftOut, rightOut);
    drawText(200, 304, b);
    glColor3f(0.5f, 0.9f, 1.0f);
    drawText(200, 276, "Summary written to results.txt");
    glColor3f(0.8f, 0.8f, 0.8f);
    drawText(200, 248, "Press R to run again or T to compare modes");
}

// ---------------- simulation step ----------------
void startFire()
{
    if (fireOn) return;
    fireOn = true;
    roomHighlightTimer = 0;
    scene = 2;
    tFire = 0;
    resultSaved = false;
    parkX = fx + 30;
    if (parkX < 140) parkX = 140;
    if (parkX > 700) parkX = 700;
    printf("[EVENT] Fire started in Room %d at (%.0f, %.0f) [%s]\n",
           fireRoom, fx, fy, naiveRouting ? "NAIVE" : "SMART");
}

void resetSim()
{
    stopAllSound();
    fireOn = false; fr = 0; frame = 0; tFire = 0;
    roomHighlightTimer = 0;
    alarmAngle = 0; alarmLevel = 0; alarmStart = -1; truckDepartStep = -1;
    scene = 1; paused = false;
    extinguishing = false; done = false;
    tAllOut = -1; tOut = -1; leftOut = 0; rightOut = 0; rescuedCount = 0;
    rescueCooldown = 0; resultSaved = false;
    truckMode = 0; truckX = 900; arriveStep = 0; ladderExtend = 0.0f;
    for (int i = 0; i < ND; i++) detOn[i] = false;
    setFireRoom(fireRoom);
    roomHighlightTimer = 0;
    initPeople();
}

void startComparison()
{
    compareMode = true;
    comparePhase = 1;
    naiveRouting = false;
    smartSafe = 0; smartTrapped = 0; smartTime = 0.0f;
    naiveSafe = 0; naiveTrapped = 0; naiveTime = 0.0f;
    resetSim();
    startFire();
}

void stepSim()
{
    frame++;
    if (roomHighlightTimer > 0) roomHighlightTimer--;
    if (!fireOn) return;
    tFire++;

    if (!extinguishing)
    {
        if (fr < 220) fr += roomSpread[fireRoom - 1];
    }
    else if (!done)
    {
        fr -= 1.2f;
        if (fr <= 0)
        {
            fr = 0;
            done = true;
            tOut = tFire;
            alarmLevel = 0;
            stopAllSound();
            printf("[EVENT] Fire extinguished at %.1fs | Safe: %d/%d | Rescued: %d | Trapped: %d\n",
                   tOut * 0.05f, escaped, N, rescuedCount, trapped);

            if (compareMode && comparePhase == 1)
            {
                smartSafe = escaped;
                smartTrapped = trapped;
                smartTime = (tAllOut >= 0) ? (tAllOut * 0.05f) : (tOut * 0.05f);
                comparePhase = 2;
                naiveRouting = true;
                resetSim();
                startFire();
                return;
            }
            else if (compareMode && comparePhase == 2)
            {
                naiveSafe = escaped;
                naiveTrapped = trapped;
                naiveTime = (tAllOut >= 0) ? (tAllOut * 0.05f) : (tOut * 0.05f);
                comparePhase = 3;
                naiveRouting = false;
                saveResultsToFile();
            }
            else if (!compareMode)
            {
                saveResultsToFile();
            }
        }
    }

    updatePeople();
    if (escaped == N && tAllOut < 0) tAllOut = tFire;

    updateAlarm();
    alarmAngle += (alarmLevel == 2) ? 30 : (alarmLevel == 1 ? 12 : 0);

    if (!done && alarmStart >= 0 && tFire - alarmStart > 120 && truckMode == 0)
    {
        truckMode = 1;
        truckDepartStep = tFire;
        printf("[EVENT] Fire service dispatched at %.1fs\n", tFire * 0.05f);
    }
    if (truckMode == 1)
    {
        truckX -= 5;
        if (truckX <= parkX)
        {
            truckX = parkX;
            truckMode = 2;
            arriveStep = tFire;
            printf("[EVENT] Fire service arrived at %.1fs\n", tFire * 0.05f);
        }
    }
    if (truckMode == 2 && !done)
    {
        if (ladderExtend < 1.0f) ladderExtend += 0.05f;
        if (!extinguishing && (escaped + trapped == N || tFire - arriveStep > 300))
            extinguishing = true;
    }

    if (scene < 3 && fr > 70) scene = 3;
    bool lb = manualLeftBlocked || bresenham(390, 340, 80, 340, false);
    bool rb = manualRightBlocked || bresenham(390, 340, 720, 340, false);
    if (scene < 4 && (lb || rb)) scene = 4;
    if (scene < 5 && truckMode == 2) scene = 5;
    if (scene < 6 && extinguishing) scene = 6;
    if (scene < 7 && done) scene = 7;
}

// ---------------- display, reshape, timer, keyboard, mouse, main ----------------
void display()
{
    glClear(GL_COLOR_BUFFER_BIT);
    drawRoad();
    drawFloor();
    drawLabels();
    drawExits();
    drawFire();
    drawWalls();
    drawDetectors();
    drawExitStatus();
    drawRoutes();
    drawPeople();
    drawWater();
    drawTruck();
    drawAlarm();
    drawResult();
    drawPanel();
    glutSwapBuffers();
}

void reshape(int w, int h)
{
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    winW = w;
    winH = h;
    glViewport(0, 0, winW, winH);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluOrtho2D(0, 800, 0, 650);
    glMatrixMode(GL_MODELVIEW);
}

void timer(int v)
{
    static int bc = 0;
    static bool turnSiren = false;
    if (!paused)
    {
        for (int s = 0; s < simSpeed; s++) stepSim();
        bc++;
        if (fireOn && !done)
        {
            bool hasAlarm = (alarmLevel > 0);
            bool hasSiren = (truckMode == 1 || truckMode == 2);
            int alarmSound = (alarmLevel == 2) ? SND_ALARM_HIGH : SND_ALARM_LOW;

            if (hasAlarm && hasSiren)
            {
                if (bc % 8 == 0)
                {
                    triggerSound(turnSiren ? SND_SIREN : alarmSound);
                    turnSiren = !turnSiren;
                }
            }
            else if (hasAlarm)
            {
                if (bc % 9 == 0) triggerSound(alarmSound);
            }
            else if (hasSiren)
            {
                if (bc % 10 == 0) triggerSound(SND_SIREN);
            }
        }
    }
    glutPostRedisplay();
    glutTimerFunc(50, timer, 0);
}

void keyboard(unsigned char key, int x, int y)
{
    if (key == 27) exit(0);
    if (key == ' ' || key == 'n' || key == 'N') startFire();
    if (key == 'p' || key == 'P')
    {
        paused = !paused;
        if (paused) stopAllSound();
    }
    if (key == '+' || key == '=') { if (simSpeed < 4) simSpeed++; }
    if (key == '-')               { if (simSpeed > 1) simSpeed--; }
    if (key == 'm' || key == 'M')
    {
        soundOn = !soundOn;
        if (!soundOn) stopAllSound();
    }
    if (key >= '1' && key <= '6')
    {
        if (!fireOn)
        {
            setFireRoom(key - '0');
        }
        else
        {
            printf("[INFO] Room keys 1-6 only select room before fire starts (press R to reset).\n");
        }
    }
    if (key == 'l' || key == 'L')
    {
        manualLeftBlocked = !manualLeftBlocked;
        printf("[EXIT] Left exit %s\n", manualLeftBlocked ? "BLOCKED" : "UNBLOCKED");
    }
    if (key == 'k' || key == 'K')
    {
        manualRightBlocked = !manualRightBlocked;
        printf("[EXIT] Right exit %s\n", manualRightBlocked ? "BLOCKED" : "UNBLOCKED");
    }
    if (key == 'b' || key == 'B')
    {
        showHazardOverlay = !showHazardOverlay;
        printf("[VIEW] Hazard radius overlay %s\n", showHazardOverlay ? "ON" : "OFF");
    }
    if (key == 'g' || key == 'G')
    {
        showGrid = !showGrid;
        printf("[VIEW] Reference grid %s\n", showGrid ? "ON" : "OFF");
    }
    if (key == 't' || key == 'T')
    {
        startComparison();
    }
    if (key == 'r' || key == 'R')
    {
        compareMode = false;
        comparePhase = 0;
        naiveRouting = false;
        resetSim();
    }
}

void mouse(int button, int state, int x, int y)
{
    if (button == GLUT_LEFT_BUTTON && state == GLUT_DOWN)
    {
        float worldX = ((float)x / (float)winW) * 800.0f;
        float worldY = ((float)(winH - y) / (float)winH) * 650.0f;
        if (worldX >= 40.0f && worldX <= 760.0f && worldY >= 120.0f && worldY <= 560.0f)
        {
            fx = worldX;
            fy = worldY;
            if (!fireOn) startFire();
            else
            {
                parkX = fx + 30;
                if (parkX < 140) parkX = 140;
                if (parkX > 700) parkX = 700;
            }
            printf("[MOUSE] Fire point set at (%.1f, %.1f) [win %dx%d]\n", worldX, worldY, winW, winH);
        }
    }
}

int main(int argc, char** argv)
{
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB);
    glutInitWindowSize(800, 650);
    glutCreateWindow("Fire Escape Path Simulation");
    glClearColor(0.1f, 0.1f, 0.12f, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluOrtho2D(0, 800, 0, 650);
    glMatrixMode(GL_MODELVIEW);
    resetSim();
    glutDisplayFunc(display);
    glutReshapeFunc(reshape);
    glutKeyboardFunc(keyboard);
    glutMouseFunc(mouse);
    glutTimerFunc(50, timer, 0);
    glutMainLoop();
    return 0;
}
