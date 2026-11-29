// Host test for src/wifi_roam.h: the saved-network list and the join / hotspot cycle.
#include "wifi_roam.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <set>
#include <string>

typedef WifiRoam R;

// A tiny world: which SSIDs are in range, whether we are joined, phones on the hotspot.
struct World {
    WifiNetList list;
    std::set<std::string> inRange;
    std::set<std::string> hidden;        // in range, joinable, but absent from scans
    bool sta = false, ap = false;
    int phones = 0, scans = 0, connects = 0, opens = 0, closes = 0, reconnects = 0;
    int joining = -1;                    // index being joined
    uint32_t joinAt = 0;                 // when that join succeeds (if in range)
};

// Run `ms` of time at 250 ms steps; scans report back after 2 s, joins take 4 s.
static void run(R &r, World &w, uint32_t &now, uint32_t ms) {
    uint32_t scanDoneAt = 0; bool scanPending = false;
    for (uint32_t end = now + ms; now < end; now += 250) {
        if (w.joining >= 0 && !w.sta && now >= w.joinAt && w.inRange.count(w.list.net[w.joining].ssid)) w.sta = true;
        if (w.sta && w.joining >= 0 && !w.inRange.count(w.list.net[w.joining].ssid)) w.sta = false;   // walked away
        if (scanPending && now >= scanDoneAt) {
            scanPending = false;
            const int best = w.list.pick([&](const char *s) { return w.inRange.count(s) > 0 && !w.hidden.count(s); });
            if (r.onScan(now, best) == R::CONNECT) { ++w.connects; w.joining = r.target(); w.joinAt = now + 4000; }
        }
        switch (r.tick(now, w.sta, w.ap ? w.phones : 0)) {
            case R::SCAN: ++w.scans; scanPending = true; scanDoneAt = now + 2000; break;
            case R::OPEN_AP: ++w.opens; w.ap = true; break;
            case R::CLOSE_AP: ++w.closes; w.ap = false; break;
            case R::RECONNECT: ++w.reconnects; w.joining = r.target(); w.joinAt = now + 4000; break;
            default: break;
        }
    }
}

int main() {
    // --- list ---
    {
        WifiNetList l;
        assert(l.upsert("Home", "pw1") == 0);
        assert(l.upsert("Car", "pw2") == 1);
        assert(l.upsert("Home", "pw1b") == 0 && strcmp(l.net[0].pass, "pw1b") == 0 && l.count == 2);
        assert(l.upsert("", "x") == -1);
        assert(l.upsert("123456789012345678901234567890123", "x") == -1);   // 33 chars
        assert(l.upsert("Open", nullptr) == 2 && l.net[2].pass[0] == 0);
        l.upsert("D", ""); l.upsert("E", "");
        assert(l.count == 5);
        assert(l.upsert("F", "f") == 4 && strcmp(l.net[4].ssid, "F") == 0 && l.count == 5);   // full: last makes room
        assert(l.remove(0) && l.count == 4 && strcmp(l.net[0].ssid, "Car") == 0);
        assert(!l.remove(7));
        assert(l.pick([](const char *s) { return strcmp(s, "F") == 0 || strcmp(s, "Open") == 0; }) == 1);   // Open before F
        assert(l.pick([](const char *) { return false; }) == -1);
    }
    // --- home network in range: joins on the first scan ---
    {
        World w; w.list.upsert("Home", "a"); w.list.upsert("Car", "b"); w.inRange = {"Home"};
        R r; uint32_t now = 0; r.begin(now, w.list.count);
        run(r, w, now, 10000);
        assert(r.phase() == R::CONNECTED && r.locked() == 0 && w.opens == 0 && w.scans == 1);
    }
    // --- second network preferred order: both in range -> the first saved one ---
    {
        World w; w.list.upsert("Car", "b"); w.list.upsert("Home", "a"); w.inRange = {"Home", "Car"};
        R r; uint32_t now = 0; r.begin(now, w.list.count);
        run(r, w, now, 10000);
        assert(r.phase() == R::CONNECTED && r.locked() == 0);
    }
    // --- nothing in range: ~90 s of scans, then the hotspot; no phone -> 90 s, then search again ---
    {
        World w; w.list.upsert("Home", "a");
        R r; uint32_t now = 0; r.begin(now, w.list.count);
        // each round: a scan (2 s) finds nothing, then one direct join attempt (15 s)
        run(r, w, now, 89000);
        printf("  no network: %d scans, %d direct attempts in 89 s\n", w.scans, w.connects);
        assert(!w.ap && w.scans == 6 && w.connects == 6);   // scans at 0, 17, 34, 51, 68, 85 s, a direct try after each
        run(r, w, now, 16000);
        assert(r.phase() == R::HOTSPOT && w.ap && w.opens == 1);   // ~1:42, after the last attempt
        const uint32_t opened = now;
        run(r, w, now, 85000);
        assert(w.ap);
        run(r, w, now, 6000);
        assert(!w.ap && w.closes == 1 && r.phase() != R::HOTSPOT);   // searching again
        printf("  hotspot open for ~%u s with no phone\n", (unsigned)((now - opened) / 1000));
        // the network comes back during the next search window -> joins
        w.inRange = {"Home"};
        run(r, w, now, 20000);
        assert(r.phase() == R::CONNECTED);
    }
    // --- a phone on the hotspot holds it open, then it closes 10 s after the phone leaves ---
    {
        World w; w.list.upsert("Home", "a");
        R r; uint32_t now = 0; r.begin(now, w.list.count);
        run(r, w, now, 105000);
        assert(w.ap);
        w.phones = 1;
        run(r, w, now, 300000);                          // 5 min with a phone on it
        assert(w.ap && r.phase() == R::HOTSPOT);
        w.phones = 0;
        run(r, w, now, 9000);
        assert(w.ap);
        run(r, w, now, 2000);
        assert(!w.ap && r.phase() != R::HOTSPOT);
    }
    // --- no saved networks: the hotspot opens at once and stays ---
    {
        World w; R r; uint32_t now = 0; r.begin(now, 0);
        run(r, w, now, 600000);
        assert(w.ap && w.opens == 1 && w.closes == 0 && w.scans == 0);
    }
    // --- dropped mid-use: locked to that network, retried every 20 s, never the hotspot ---
    {
        World w; w.list.upsert("Home", "a"); w.list.upsert("Car", "b"); w.inRange = {"Car", "Home"};
        R r; uint32_t now = 0; r.begin(now, w.list.count);
        run(r, w, now, 10000);
        assert(r.phase() == R::CONNECTED && r.locked() == 0);
        w.inRange = {"Car"};                             // home network gone, car still there
        run(r, w, now, 600000);
        assert(r.phase() == R::LOCKED && r.target() == 0 && w.opens == 0 && w.connects == 1);
        assert(w.reconnects >= 28 && w.reconnects <= 31);
        w.inRange = {"Home"};
        run(r, w, now, 30000);
        assert(r.phase() == R::CONNECTED && r.locked() == 0);
    }
    // --- a join attempt that never completes times out and the search goes on ---
    {
        World w; w.list.upsert("Ghost", "a"); w.inRange = {"Ghost"};
        R r; uint32_t now = 0; r.begin(now, w.list.count);
        // make the join never succeed: scan sees it, but joining needs it in range at joinAt
        run(r, w, now, 1000);
        w.inRange.clear();
        // the scan in flight still reports "Ghost" visible? no: results are evaluated at report time
        run(r, w, now, 100000);
        assert(r.phase() == R::HOTSPOT);
    }
    // --- a hidden network (never in a scan) is still found by the direct join ---
    {
        World w; w.list.upsert("Visible-but-away", "a"); w.list.upsert("HiddenHome", "b");
        w.inRange = {"HiddenHome"}; w.hidden = {"HiddenHome"};
        R r; uint32_t now = 0; r.begin(now, w.list.count);
        run(r, w, now, 60000);
        assert(r.phase() == R::CONNECTED && r.locked() == 1 && w.opens == 0);
        printf("  hidden network joined after %d direct attempt(s)\n", w.connects);
    }
    // --- a scan that never reports back is abandoned ---
    {
        R r; uint32_t now = 0; r.begin(now, 1);
        assert(r.tick(now, false, 0) == R::SCAN);
        for (now = 250; now < 13000; now += 250) r.tick(now, false, 0);
        assert(!r.scanning());
        int scans = 0;
        for (; now < 31000; now += 250) if (r.tick(now, false, 0) == R::SCAN) ++scans;
        assert(scans >= 1);
    }
    printf("  wifi_roam: OK\n");
    return 0;
}
