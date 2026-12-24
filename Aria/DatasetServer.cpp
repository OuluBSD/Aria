#include "Aria.h"
#include <climits> // INT_MAX (DescribeSchedules age clamp)

NAMESPACE_UPP

// ---------------------------------------------------------------------------
// Pure helpers
// ---------------------------------------------------------------------------

static int DsHexVal(char c) {
	if(c >= '0' && c <= '9') return c - '0';
	if(c >= 'a' && c <= 'f') return c - 'a' + 10;
	if(c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

String DsPercentDecode(const String& s) {
	String r;
	for(int i = 0; i < s.GetLength(); i++) {
		char c = s[i];
		if(c == '+') {
			r.Cat(' ');
		}
		else if(c == '%' && i + 2 < s.GetLength()) {
			int h = DsHexVal(s[i + 1]), l = DsHexVal(s[i + 2]);
			if(h >= 0 && l >= 0) {
				r.Cat((char)(h * 16 + l));
				i += 2;
			}
			else {
				r.Cat(c); // invalid escape stays untouched
			}
		}
		else {
			r.Cat(c);
		}
	}
	return r;
}

bool DsParseQuery(const String& qs, VectorMap<String, String>& out) {
	out.Clear();
	if(qs.IsEmpty())
		return false;
	int start = 0;
	for(int i = 0; ; i++) {
		if(i < qs.GetLength() && qs[i] != '&')
			continue;
		String token = qs.Mid(start, i - start);
		start = i + 1;
		if(token.IsEmpty())
			continue;
		int eq = token.Find('=');
		String k = DsPercentDecode(eq >= 0 ? token.Mid(0, eq) : token);
		String v = DsPercentDecode(eq >= 0 ? token.Mid(eq + 1) : String());
		if(!k.IsEmpty())
			out.GetAdd(k) = v; // later duplicates overwrite earlier ones
		if(i == qs.GetLength())
			break;
	}
	return true;
}

bool DsMatchSpreadsPath(const String& path_in, String& country_out) {
	country_out.Clear();
	String path = path_in;
	int q = path.Find('?');
	if(q >= 0)
		path = path.Mid(0, q);
	while(path.GetLength() > 0 && path[path.GetLength() - 1] == '/')
		path = path.Mid(0, path.GetLength() - 1);
	// "/brokers/" is 9 chars, "/spreads" is 8.
	if(!path.StartsWith("/brokers/") || !path.EndsWith("/spreads"))
		return false;
	String mid = path.Mid(9, path.GetLength() - 9 - 8);
	if(mid.IsEmpty() || mid.Find('/') >= 0)
		return false;
	country_out = ToLower(mid.ToWString()).ToString();
	return true;
}

bool DsIntervalAllowed(int seconds) {
	return seconds >= 60 && seconds <= 86400;
}

String DsHttpResponse(int status, const String& reason, const String& body,
                      const String& content_type) {
	String r;
	r << "HTTP/1.1 " << status << " " << reason << "\r\n"
	  << "Content-Type: " << content_type << "\r\n"
	  << "Content-Length: " << body.GetLength() << "\r\n"
	  << "Connection: close\r\n"
	  << "Access-Control-Allow-Origin: *\r\n"
	  << "\r\n";
	r += body;
	return r;
}

String DsBuildBrokersJson(const ForexManager& fm, const String& country) {
	String want = ToLower(country.ToWString()).ToString();
	JsonArray rows;
	int count = 0;
	for(int i = 0; i < fm.brokers.GetCount(); i++) {
		const BrokerSpread& b = fm.brokers[i];
		if(b.country != want)
			continue;
		Json row;
		row("country", b.country)("slug", b.slug)("name", b.name)
		   ("founded", b.founded)("domestic_license", b.domestic_license)
		   ("regulators", b.regulators)("headquarters", b.headquarters)
		   ("website", b.website)("ceo", b.ceo)("employed", b.employed)
		   ("explorers", b.explorers)("awards", b.awards)("social_media", b.social_media)
		   ("max_leverage", b.max_leverage)("platforms", b.platforms)("min_trade", b.min_trade)
		   ("pairs_count", b.pairs_count)("markets", b.markets)("commission", b.commission)
		   ("account_manager", b.account_manager)("apps", b.apps)("fifo", b.fifo)
		   ("deposit_options", b.deposit_options)("min_deposit", b.min_deposit)
		   ("base_currency", b.base_currency)("languages", b.languages)
		   ("contact_options", b.contact_options)("fees", b.fees)("demo_exp", b.demo_exp);
		// Json builder keys are const char* — pass String keys via Begin().
		Json sp;
		for(int j = 0; j < b.spreads.GetCount(); j++)
			sp(b.spreads.GetKey(j).Begin(), b.spreads[j]);
		Json ad;
		for(int j = 0; j < b.addons.GetCount(); j++)
			ad(b.addons.GetKey(j).Begin(), b.addons[j]);
		row("spreads", sp)("addons", ad)("updated", b.updated);
		rows.CatRaw(~row);
		count++;
	}
	Json doc;
	doc("country", want)("generated", GetUtcTime())("count", count)("brokers", rows);
	return doc.ToString();
}

// ---------------------------------------------------------------------------
// Runtime
// ---------------------------------------------------------------------------

bool DatasetServer::Listen(int port) {
	// WSAStartup / socket init happens automatically inside Core's Socket.
	if(!listener.Listen(port, 16)) {
		Cerr() << "DatasetServer: cannot listen on port " << port << ": "
		       << listener.GetErrorDesc() << "\n";
		return false;
	}
	Cout() << "DatasetServer: listening on port " << port << "\n";
	return true;
}

void DatasetServer::DropConn(DsKey key) {
	int i = conns.Find(key);
	if(i < 0)
		return;
	TcpSocket* p = conns[i];
	if(p) {
		p->Close();
		delete p;
	}
	conns.Remove(i);
}

void DatasetServer::Close() {
	Vector<DsKey> keys;
	for(int i = 0; i < conns.GetCount(); i++)
		keys.Add(conns.GetKey(i));
	for(int i = 0; i < keys.GetCount(); i++)
		DropConn(keys[i]);
	listener.Close();
}

void DatasetServer::Pump() {
	if(!listener.IsOpen())
		return;
	// One select() over listener + every open connection, zero timeout.
	SocketWaitEvent wev;
	Vector<DsKey> watched; // index 0 = listener (sentinel key 0), rest = conn handles
	wev.Add(listener.GetSOCKET(), WAIT_READ);
	watched.Add(0);
	for(int i = 0; i < conns.GetCount(); i++) {
		wev.Add(conns[i]->GetSOCKET(), WAIT_READ);
		watched.Add((DsKey)(size_t)conns[i]->GetSOCKET());
	}
	// Explicit 1 ms, NOT 0: SocketWaitEvent::Wait routes a Null-ish timeout to
	// select(NULL) = block forever, and U++ Null-vs-zero semantics make 0 unsafe.
	if(wev.Wait(1) <= 0)
		return;

	if((wev.Get(0) & WAIT_READ) != 0) {
		// Drain pending accepts without blocking: Accept borrows the timeout
		// of the accepting socket, so Timeout(1) makes an empty queue fail fast.
		for(;;) {
			TcpSocket* c = new TcpSocket;
			c->Timeout(1);
			if(!c->Accept(listener)) {
				delete c;
				break;
			}
			c->Timeout(SERVE_TIMEOUT_MS);
			DsKey key = (DsKey)(size_t)c->GetSOCKET();
			if(conns.Find(key) >= 0) {
				delete c;
				continue;
			}
			conns.Add(key, c);
		}
	}

	for(int i = 1; i < watched.GetCount(); i++) {
		if((wev.Get(i) & WAIT_READ) == 0)
			continue;
		int ci = conns.Find(watched[i]);
		if(ci < 0)
			continue;
		DsKey key = watched[i];
		HandleClient(*conns[ci], key);
	}
}

void DatasetServer::HandleClient(TcpSocket& c, DsKey key) {
	HttpHeader hdr;
	if(!hdr.Read(c) || hdr.GetMethod().IsEmpty()) {
		Cout() << "DatasetServer: dropped stalled/incomplete connection from "
		       << c.GetPeerAddr() << "\n";
		DropConn(key);
		return;
	}
	String method = hdr.GetMethod();
	String uri = hdr.GetURI();
	String resp = Route(method, uri);
	c.PutAll(resp);
	Cout() << "DatasetServer: " << method << " " << uri << " -> "
	       << resp.GetLength() << " bytes (" << c.GetPeerAddr() << ")\n";
	DropConn(key);
}

String DatasetServer::Route(const String& method, const String& uri) {
	String path = uri;
	String qs;
	int q = uri.Find('?');
	if(q >= 0) {
		path = uri.Mid(0, q);
		qs = uri.Mid(q + 1);
	}
	String unused_country;
	if(DsMatchSpreadsPath(path, unused_country)) {
		return DsHttpResponse(200, "OK", DsBuildBrokersJson(fm, unused_country));
	}
	if(path == "/health") {
		Json doc;
		doc("status", "ok")("brokers", fm.brokers.GetCount())("scheduled", schedules.GetCount());
		return DsHttpResponse(200, "OK", doc.ToString());
	}
	if(path == "/admin/interval" || path == "/admin/refresh") {
		VectorMap<String, String> params;
		DsParseQuery(qs, params);
		String country = params.Get("country", "");
		if(country.IsEmpty())
			return DsHttpResponse(400, "Bad Request",
			                      String("{\"ok\":false,\"error\":\"missing country\"}"));
		country = ToLower(country.ToWString()).ToString();
		if(path == "/admin/interval") {
			String sv = params.Get("seconds", "");
			if(sv.IsEmpty())
				return DsHttpResponse(400, "Bad Request",
				                      String("{\"ok\":false,\"error\":\"missing seconds\"}"));
			// Explicit digit guard: this fork's Scan* family does not reliably
			// reject garbage (repo CI history), so validate before scanning.
			bool digits = true;
			for(int i = 0; i < sv.GetLength(); i++)
				if(!IsDigit(sv[i])) { digits = false; break; }
			if(!digits)
				return DsHttpResponse(400, "Bad Request",
				                      String("{\"ok\":false,\"error\":\"seconds must be an integer\"}"));
			int sec = ScanInt(sv.Begin());
			if(!SetInterval(country, sec))
				return DsHttpResponse(400, "Bad Request",
				                      String("{\"ok\":false,\"error\":\"interval out of band 60..86400\"}"));
			Json doc;
			doc("ok", true)("country", country)("interval_sec", sec);
			return DsHttpResponse(200, "OK", doc.ToString());
		}
		// /admin/refresh: queue an immediate scrape for the loop owner.
		DsSchedule& sch = ScheduleFor(country);
		sch.refresh_requested = true;
		Json doc;
		doc("ok", true)("country", country)("queued", true);
		return DsHttpResponse(202, "Accepted", doc.ToString());
	}
	return DsHttpResponse(404, "Not Found",
	                      String("{\"ok\":false,\"error\":\"not found\"}"));
}

DsSchedule& DatasetServer::ScheduleFor(const String& country) {
	String want = ToLower(country.ToWString()).ToString();
	return schedules.GetAdd(want);
}

bool DatasetServer::AnyDue(Time now, String& country_out) const {
	for(int i = 0; i < schedules.GetCount(); i++) {
		const DsSchedule& s = schedules[i];
		bool due = s.refresh_requested || IsNull(s.last_run)
		         || (now - s.last_run) >= s.interval_sec;
		if(due) {
			country_out = schedules.GetKey(i);
			return true;
		}
	}
	return false;
}

void DatasetServer::MarkRun(const String& country, Time now) {
	DsSchedule& s = ScheduleFor(country);
	s.last_run = now;
	s.refresh_requested = false;
}

bool DatasetServer::SetInterval(const String& country, int seconds) {
	if(!DsIntervalAllowed(seconds))
		return false;
	ScheduleFor(country).interval_sec = seconds;
	return true;
}

String DatasetServer::DescribeSchedules() const {
	String r;
	for(int i = 0; i < schedules.GetCount(); i++) {
		const DsSchedule& s = schedules[i];
		if(i)
			r += ", ";
		r += schedules.GetKey(i);
		r += ":";
		r += Format("%d", s.interval_sec);
		r += "s";
		if(s.refresh_requested)
			r += "+refresh";
		if(IsNull(s.last_run)) {
			r += " (never)";
		}
		else {
			// Age is display-only; the int cast is cosmetic for absurd ages.
			int64 age = GetUtcTime() - s.last_run;
			r += " (last ";
			r += Format("%d", age > INT_MAX ? (int)INT_MAX : (int)age);
			r += "s ago)";
		}
	}
	return r;
}

END_UPP_NAMESPACE