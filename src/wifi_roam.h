// Saved WiFi networks + the join / setup-hotspot cycle. Pure and header-only (no Arduino,
// no WiFi calls), so the host tests can drive it (tests/wifi_roam_test.cpp); main.cpp
// does the WiFi calls each Action asks for.
//
//   boot -> SEARCH: scan for the saved networks every scanEveryMs and join the first one
//                   in the list that is in range (the list is in the order networks were
//                   added), for searchMs. A scan that finds none of them is followed by one
//                   direct join attempt (the next saved network in turn): a hidden network
//                   never shows up in a scan, but a direct join still finds it.
//        -> HOTSPOT: nothing joined: open the setup hotspot for apMs. A phone that joins
//                   holds it open until it leaves (plus apGraceMs). Then SEARCH again.
//   joined -> CONNECTED. If the link drops, LOCKED: retry that same network every
//                   lockedRetryMs for the rest of this boot (no searching, no hotspot).
//   No saved networks at all: the hotspot stays open.
#pragma once
#include <stdint.h>
#include <string.h>

#define WIFI_MAX_NETS   5
#define WIFI_SSID_MAX   32
#define WIFI_PASS_MAX   64

struct WifiNet {
    char ssid[WIFI_SSID_MAX + 1];
    char pass[WIFI_PASS_MAX + 1];
};

// The saved networks, in priority order (first added = tried first).
struct WifiNetList {
    WifiNet net[WIFI_MAX_NETS];
    int     count = 0;

    int find(const char *ssid) const {
        for (int i = 0; i < count; ++i)
            if (strcmp(net[i].ssid, ssid) == 0) return i;
        return -1;
    }
    // Add a network, or update the password of one already saved (it keeps its place).
    // When the list is full, the last entry makes room. Returns its index, or -1 for an
    // empty / over-long SSID or an over-long password.
    int upsert(const char *ssid, const char *pass) {
        if (!ssid || !ssid[0] || strlen(ssid) > WIFI_SSID_MAX) return -1;
        if (!pass) pass = "";
        if (strlen(pass) > WIFI_PASS_MAX) return -1;
        int i = find(ssid);
        if (i < 0) {
            i = (count < WIFI_MAX_NETS) ? count++ : WIFI_MAX_NETS - 1;
            strncpy(net[i].ssid, ssid, WIFI_SSID_MAX);
            net[i].ssid[WIFI_SSID_MAX] = 0;
        }
        strncpy(net[i].pass, pass, WIFI_PASS_MAX);
        net[i].pass[WIFI_PASS_MAX] = 0;
        return i;
    }
    bool remove(int i) {
        if (i < 0 || i >= count) return false;
        for (int k = i; k < count - 1; ++k) net[k] = net[k + 1];
        --count;
        memset(&net[count], 0, sizeof(WifiNet));
        return true;
    }
    // The first saved network (in list order) among the SSIDs a scan found, or -1.
    template <typename VisibleFn>   // bool visible(const char *ssid)
    int pick(VisibleFn &&visible) const {
        for (int i = 0; i < count; ++i)
            if (visible(net[i].ssid)) return i;
        return -1;
    }
};

struct WifiRoamTiming {
    uint32_t searchMs       = 90000;   // look for saved networks this long...
    uint32_t scanEveryMs    = 15000;   // ...scanning this often
    uint32_t connectMs      = 15000;   // give one join attempt this long
    uint32_t scanTimeoutMs  = 12000;   // a scan that never reports back is given up after this
    uint32_t apMs           = 90000;   // setup hotspot with no phone on it: up this long
    uint32_t apGraceMs      = 10000;   // a phone that left: wait this long before closing
    uint32_t lockedRetryMs  = 20000;   // locked to a network that dropped: retry this often
};

class WifiRoam {
public:
    enum Phase  { SEARCH, CONNECTING, CONNECTED, LOCKED, HOTSPOT };
    enum Action { NONE, SCAN, CONNECT, OPEN_AP, CLOSE_AP, RECONNECT };

    explicit WifiRoam(const WifiRoamTiming &t = WifiRoamTiming()) : t_(t) {}

    void begin(uint32_t now, int savedCount) {
        saved_ = savedCount;
        target_ = locked_ = -1;
        blind_ = 0;
        scanning_ = false;
        startSearch(now);
    }
    void setSavedCount(int n) { saved_ = n; }

    // Call often. staUp: joined with an IP. apClients: phones on the setup hotspot.
    Action tick(uint32_t now, bool staUp, int apClients) {
        switch (phase_) {
        case SEARCH:
            if (staUp) return joined(target_ >= 0 ? target_ : 0);
            if (scanning_ && now - scanMs_ >= t_.scanTimeoutMs) scanning_ = false;   // lost scan
            if (saved_ == 0 || (!scanning_ && now - phaseMs_ >= t_.searchMs)) return openAp(now);
            if (!scanning_ && (int32_t)(now - nextScanMs_) >= 0) {
                scanning_ = true;
                scanMs_ = now;
                nextScanMs_ = now + t_.scanEveryMs;
                return SCAN;
            }
            return NONE;
        case CONNECTING:
            if (staUp) return joined(target_);
            if (now - connectMs_ >= t_.connectMs) {
                phase_ = SEARCH;                     // same search window; it may now be over
                return tick(now, staUp, apClients);
            }
            return NONE;
        case CONNECTED:
            if (staUp) return NONE;
            phase_ = LOCKED;
            nextRetryMs_ = now + t_.lockedRetryMs;
            return RECONNECT;
        case LOCKED:
            if (staUp) { phase_ = CONNECTED; return NONE; }
            if ((int32_t)(now - nextRetryMs_) >= 0) {
                nextRetryMs_ = now + t_.lockedRetryMs;
                return RECONNECT;
            }
            return NONE;
        case HOTSPOT:
            if (apClients > 0) { clientSeen_ = true; lastClientMs_ = now; }
            if (saved_ == 0) return NONE;           // nothing to look for: stay open
            if (clientSeen_ ? (apClients == 0 && now - lastClientMs_ >= t_.apGraceMs)
                            : (now - phaseMs_ >= t_.apMs)) {
                startSearch(now);
                return CLOSE_AP;
            }
            return NONE;
        }
        return NONE;
    }

    // A scan finished; best = WifiNetList::pick() over its results (-1: none, or it failed).
    Action onScan(uint32_t now, int best) {
        scanning_ = false;
        if (phase_ != SEARCH || saved_ <= 0) return NONE;
        if (best < 0) best = blind_++ % saved_;     // none seen: try one directly (hidden SSIDs)
        target_ = best;
        phase_ = CONNECTING;
        connectMs_ = now;
        return CONNECT;
    }

    Phase phase() const { return phase_; }
    int   target() const { return target_; }        // the network CONNECT / RECONNECT means
    int   locked() const { return locked_; }
    bool  scanning() const { return scanning_; }

private:
    Action joined(int idx) {
        phase_ = CONNECTED;
        locked_ = target_ = idx;
        return NONE;
    }
    void startSearch(uint32_t now) {
        phase_ = SEARCH;
        phaseMs_ = now;
        nextScanMs_ = now;
        clientSeen_ = false;
    }
    Action openAp(uint32_t now) {
        phase_ = HOTSPOT;
        phaseMs_ = now;
        clientSeen_ = false;
        return OPEN_AP;
    }

    WifiRoamTiming t_;
    Phase    phase_ = SEARCH;
    int      saved_ = 0, target_ = -1, locked_ = -1, blind_ = 0;
    bool     scanning_ = false, clientSeen_ = false;
    uint32_t phaseMs_ = 0, scanMs_ = 0, nextScanMs_ = 0, connectMs_ = 0, nextRetryMs_ = 0, lastClientMs_ = 0;
};
