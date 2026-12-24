#ifndef _Aria_DatasetServer_h_
#define _Aria_DatasetServer_h_

#include "Aria.h"

// D13 Stage B: serve the cached broker-spread dataset as JSON over IP:port.
//
// Design constraints (settled in tmp/2026-12-24-ff-site-survey-and-tasks.md §6):
//   - one browser navigator per process, so scraping must stay serialized:
//     the server NEVER spawns threads and never scrapes by itself. It only
//     serves cached rows and tracks per-country schedules; the loop owner
//     (AriaCLI 'serve') pumps it, notices due countries, and runs exactly one
//     scrape step per iteration.
//   - hourly is the DEFAULT interval, but clients (Overlook) must be able to
//     change it at runtime and trigger on-demand refreshes (high-volatility
//     windows): hence the /admin endpoints and the per-country DsSchedule.
//   - transport rides the fork's Core Socket/HttpHeader layer (Inet.h):
//     no Net package exists in this fork, but Core ships TcpSocket,
//     HttpHeader::Read and SocketWaitEvent, so no hand-rolled winsock.
//     Known limitation: request BODIES are ignored (query-string params
//     only), and a stalled client can hold Pump() for up to the serve
//     timeout — single-threaded cooperative design, documented trade-off.
//
// Everything below the "runtime" line is browser-free and side-effect-free;
// AriaCheck pins the wire contract without touching a socket.

struct DsSchedule : Moveable<DsSchedule> {
	int    interval_sec = 3600; // hourly default; client-changeable via admin API
	Time   last_run;            // Void until the first completed scrape
	bool   refresh_requested = false; // on-demand trigger, consumed by MarkRun
};

// ---------------------------------------------------------------------------
// Pure helpers (AriaCheck-covered)
// ---------------------------------------------------------------------------

// Renders every cached BrokerSpread row for `country` (case-insensitive) as
// one JSON envelope:
//   {"country":..., "generated":<ISO>, "count":N, "brokers":[ {...}, ... ]}
// Profile fields pass through as the raw page text captured in Stage A;
// spreads/addons become nested objects keyed by the FF pair names. Quoting
// and escaping go through Core's Json/AsJSON builders, so names containing
// quotes (the live pages have them) survive a ParseJSON round trip.
String DsBuildBrokersJson(const ForexManager& fm, const String& country);

// Splits "a=1&b=2" into k/v pairs (percent-decoded). Entries without '='
// map to an empty value; later duplicates overwrite earlier ones.
// Returns false when the text is empty.
bool DsParseQuery(const String& qs, VectorMap<String, String>& out);

// Percent-decoding (%XX, '+' -> space); invalid escapes stay untouched.
String DsPercentDecode(const String& s);

// Extracts the country from "/brokers/<country>/spreads[?query]" (tolerates
// a trailing slash and case differences). False for any other shape.
bool DsMatchSpreadsPath(const String& path, String& country_out);

// Runtime sanity band for client-requested intervals: 60 s .. 24 h.
bool DsIntervalAllowed(int seconds);

// Builds a complete HTTP/1.1 response (Content-Length, Connection: close,
// permissive CORS for LAN dashboards). Pure string assembly.
String DsHttpResponse(int status, const String& reason, const String& body,
                      const String& content_type = "application/json");

// ---------------------------------------------------------------------------
// Runtime (sockets; exercised live, not in AriaCheck)
// ---------------------------------------------------------------------------

class DatasetServer {
	enum { SERVE_TIMEOUT_MS = 2000 }; // max a stalled client may hold Pump()
	typedef unsigned long long DsKey; // SOCKET-sized connection key (both platforms)

	ForexManager& fm;
	Socket                 listener;
	VectorMap<DsKey, TcpSocket *> conns; // accepted, not yet served
	VectorMap<String, DsSchedule> schedules;

	void  HandleClient(TcpSocket& c, DsKey key);
	String Route(const String& method, const String& uri);
	void  DropConn(DsKey key);

public:
	explicit DatasetServer(ForexManager& fm) : fm(fm) {}
	~DatasetServer() { Close(); }

	bool Listen(int port);   // binds the listener; false on failure
	void Close();

	// Serve whatever is ready right now (timeout-0 readiness poll, then at
	// most one bounded read per ready client). The cooperative loop calls
	// this between scrape steps; never blocks on an idle server.
	void Pump();

	// --- scheduler surface for the loop owner ---
	DsSchedule& ScheduleFor(const String& country);      // creates on demand
	bool AnyDue(Time now, String& country_out) const;    // first due country
	void MarkRun(const String& country, Time now);       // stamps + clears refresh
	bool SetInterval(const String& country, int seconds);// validates the band
	String DescribeSchedules() const;                    // for logs / health
};

#endif