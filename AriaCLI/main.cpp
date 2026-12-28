#include <Core/Core.h>
#include <Aria/Aria.h>
#include <Aria/NewsScraper.h>
#include <Aria/ForexScraper.h>
#include <Aria/FacebookScraper.h>
#include <Aria/NettiautoScraper.h>
#include <Aria/ListingScorer.h>
#include <ByteVM/ByteVM.h>

using namespace Upp;

struct Command {
	virtual ~Command() {}
	virtual String GetName() const = 0;
	virtual Vector<String> GetAliases() const { return {}; }
	virtual String GetDescription() const = 0;
	virtual void ShowHelp() const = 0;
	virtual void Execute(const Vector<String>& args) = 0;
};

void EnsureSession(AriaNavigator& nav) {
	if (!nav.ConnectToSession()) {
		Cout() << "Starting new browser session...\n";
		//Visible by default per Seppo ruling 2026-12-26; --headless/ARIA_HEADLESS opts out.
		//Dedicated automation profile per Seppo ruling 2026-12-27.
		nav.StartSession("firefox", IsHeadlessMode(), true, GetAutomationProfilePath());
	}
}

static PyValue builtin_wait_time(const Vector<PyValue>& args, void*) {
	if(args.GetCount() < 1) return PyValue::None();
	Sleep((int)(args[0].AsDouble() * 1000));
	return PyValue::None();
}

static PyValue builtin_exit(const Vector<PyValue>& args, void*) {
	int code = args.GetCount() >= 1 ? (int)args[0].AsInt64() : 0;
	_exit(code);
	return PyValue::None();
}

static Array<Command> sCommands;

void ExecuteCommand(const Vector<String>& args);
void ExecuteCommand(const String& cmdLine);

//Splits a script-supplied command string into arguments honouring single/double quotes,
//so 'nav url eval "document.title + 1"' keeps its script intact instead of shredding on spaces.
static Vector<String> SplitQuotedArgs(const String& s) {
	Vector<String> args;
	String cur;
	int quote = 0;
	for (int i = 0; i < s.GetLength(); i++) {
		char c = s[i];
		if (quote) {
			if (c == quote) quote = 0;
			else cur.Cat(c);
		}
		else if (c == '\'' || c == '"') {
			quote = c;
		}
		else if (IsSpace(c)) {
			if (!cur.IsEmpty()) { args.Add(cur); cur.Clear(); }
		}
		else {
			cur.Cat(c);
		}
	}
	if (!cur.IsEmpty()) args.Add(cur);
	return args;
}

void ExecuteCommand(const String& cmdLine) {
	ExecuteCommand(SplitQuotedArgs(cmdLine));
}

void ExecuteCommand(const Vector<String>& raw_args) {
	if (raw_args.IsEmpty()) return;

	String cmdName = raw_args[0];
	Vector<String> sub_args;
	for(int i = 1; i < raw_args.GetCount(); i++) sub_args.Add(raw_args[i]);
	
	Command* found = nullptr;
	for(int i = 0; i < sCommands.GetCount(); i++) {
		if (sCommands[i].GetName() == cmdName) { found = &sCommands[i]; break; }
		for(const auto& a : sCommands[i].GetAliases()) if (a == cmdName) { found = &sCommands[i]; break; }
	}
	
	if (found) {
		//The WebDriver layer throws std::runtime_error exclusively (Resource.h / ErrorHandling.h),
		//while individual commands historically caught only Exc — a transport error would fly
		//past every handler into std::terminate. Reproduced live via
		//'AriaCLI navigator open google.com' under dbg.exe: exception=0xe06d7363, firstChance=1,
		//uncaught C++ throw on geckodriver's rejection of the scheme-less URL "open".
		//Containment at the dispatch level keeps EVERY command failure a clean error line.
		try {
			found->Execute(sub_args);
		} catch (const Exc& e) {
			Cerr() << "Error: " << e << "\n";
		} catch (const std::exception& e) {
			Cerr() << "Error: " << String(e.what()) << "\n";
		} catch (...) {
			Cerr() << "Error: unknown exception\n";
		}
	} else {
		Cout() << "Unknown command: " << cmdName << "\n";
	}
}

struct ScriptCommand : Command {
	String GetName() const override { return "script"; }
	Vector<String> GetAliases() const override { return {"run", "test"}; }
	String GetDescription() const override { return "Run a ByteVM (Python) script"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI script <path_to_script.py>\n";
	}
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() < 1) { ShowHelp(); return; }
		
		String path = args[0];
		String source = LoadFile(path);
		if (source.IsEmpty()) {
			Cerr() << "Error: Could not load script " << path << "\n";
			return;
		}

		try {
			PyVM vm;
			//GetGlobals() hands back a copy; the reference form is required so the
			//bindings below land in the VM's own globals dict. Globals is a dict-style
			//PyValue, populated via SetItem (there is no GetAdd on PyValue).
			PyValue& globals = vm.GetGlobalsRW();
			if (globals.IsNone())
				globals = PyValue::Dict();

			globals.SetItem(PyValue("wait_time"), PyValue::Function("wait_time", builtin_wait_time));
			globals.SetItem(PyValue("_exit"), PyValue::Function("_exit", builtin_exit));
			globals.SetItem(PyValue("exit"), PyValue::Function("exit", builtin_exit));

			globals.SetItem(PyValue("log"), PyValue::Function("log", [](const Vector<PyValue>& args, void*) {
				for(int i = 0; i < args.GetCount(); i++) {
					if(i) Cout() << " ";
					Cout() << args[i].ToString();
				}
				Cout() << "\n";
				Cout().Flush();
				return PyValue::None();
			}));

			globals.SetItem(PyValue("cli"), PyValue::Function("cli", [](const Vector<PyValue>& args, void*) {
				if(args.GetCount() >= 1) ExecuteCommand(args[0].ToString());
				return PyValue::None();
			}));

			static AriaNavigator sNav;
			globals.SetItem(PyValue("navigate"), PyValue::Function("navigate", [](const Vector<PyValue>& args, void*) {
				if(args.GetCount() >= 1) {
					EnsureSession(sNav);
					sNav.Navigate(args[0].ToString());
				}
				return PyValue::None();
			}));
			globals.SetItem(PyValue("eval"), PyValue::Function("eval", [](const Vector<PyValue>& args, void*) {
				if(args.GetCount() >= 1) {
					EnsureSession(sNav);
					return PyValue::FromValue(sNav.Eval(args[0].ToString()));
				}
				return PyValue::None();
			}));

			globals.SetItem(PyValue("find"), PyValue::Function("find", [](const Vector<PyValue>&, void*) { return PyValue::None(); }));
			globals.SetItem(PyValue("dump_ui"), PyValue::Function("dump_ui", [](const Vector<PyValue>&, void*) { return PyValue(""); }));

			Tokenizer tokenizer;
			tokenizer.SkipPythonComments(true);
			if (!tokenizer.Process(source, path)) {
				Cerr() << "Compilation Error: Tokenization failed\n";
				return;
			}
			tokenizer.CombineTokens();
			
			PyCompiler compiler(tokenizer.GetTokens());
			Vector<PyIR> ir;
			compiler.Compile(ir);
			
			vm.SetIR(ir);
			vm.Run();
		} catch (const Exc& e) {
			if(e.Find("EXIT:0") >= 0) return;
			Cerr() << "Runtime Error: " << e << "\n";
		}
	}
};

struct NewsCommand : Command {
	String GetName() const override { return "news"; }
	Vector<String> GetAliases() const override { return {"n"}; }
	String GetDescription() const override { return "Manage news items and scrapers"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI news <subcommand>\n\n"
		       << "subcommands:\n"
		       << "  scrape        Run scrapers for all sources\n"
		       << "  list          Show persisted news items\n"
		       << "  clear         Clear news database\n";
	}
	
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() == 0) { ShowHelp(); return; }
		
		String sub = args[0];
		String path = ConfigFile("News.bin");
		
		if (sub == "scrape") {
			AriaNavigator navigator;
			EnsureSession(navigator);
			SiteManager sm;
			NewsScraper scraper(navigator, sm);
			
			VectorMap<String, NewsItem> items;
			LoadFromFile(items, path);
			
			struct Site : Moveable<Site> {
				String name;
				String url;
				Site(const String& n, const String& u) : name(n), url(u) {}
				Site() {}
			};
			Vector<Site> sites;
			sites << Site("ZeroHedge", "https://www.zerohedge.com/")
			      << Site("HackerNews", "https://news.ycombinator.com/")
			      << Site("ForexFactory", "https://www.forexfactory.com/")
			      << Site("FXStreet", "https://www.fxstreet.com")
			      << Site("Investing", "https://www.investing.com")
			      << Site("Discord", "https://discord.com/channels/283274943754665984/1363100565890007041")
			      << Site("Discord", "https://discord.com/channels/283274943754665984/675830944371965953");
			
			for(const auto& s : sites) {
				Cout() << "Scraping " << s.name << "...\n";
				ValueArray res = scraper.ScrapeSite(s.name, s.url);
				for(const Value& v : res) {
					String u = v["url"];
					if(u.IsEmpty()) continue;
					if(items.Find(u) < 0) {
						NewsItem& n = items.Add(u);
						n.url = u;
						n.title = v["title"];
						n.source = v["source"];
						n.published = GetUtcTime();
						n.id = u;
					}
				}
			}
			StoreToFile(items, path);
			Cout() << "✓ Done. Total items: " << items.GetCount() << "\n";
		}
		else if (sub == "list") {
			bool all = args.GetCount() > 1 && args[1] == "all";
			VectorMap<String, NewsItem> items;
			if (LoadFromFile(items, path)) {
				Cout() << "Persisted News Items (" << items.GetCount() << "):\n";
				for(int i = 0; i < items.GetCount(); i++) {
					const auto& n = items[i];
					Cout() << "--------------------------------------------------\n";
					Cout() << "Source:    " << n.source << "\n";
					Cout() << "Title:     " << n.title << "\n";
					Cout() << "URL:       " << n.url << "\n";
					Cout() << "Published: " << n.published << "\n";
					
					if (!all && i >= 19) {
						Cout() << "--------------------------------------------------\n";
						Cout() << "... and " << (items.GetCount() - i - 1) << " more. Use 'list all' to see everything.\n";
						break;
					}
				}
				Cout() << "--------------------------------------------------\n";
			} else {
				Cout() << "No news data found at " << path << "\n";
			}
		}
		else if (sub == "clear") {
			FileDelete(path);
			Cout() << "News database cleared.\n";
		}
		else if (sub == "path") {
			Cout() << path << "\n";
		}
		else {
			Cout() << "Unknown news subcommand: " << sub << "\n";
		}
	}
};

struct NavigatorCommand : Command {
	String GetName() const override { return "navigator"; }
	Vector<String> GetAliases() const override { return {"nav"}; }
	String GetDescription() const override { return "Direct navigator control"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI nav [--headless] <url> [eval <js>]\n"
		       << "  --headless start the browser invisibly (default is a visible window)\n"
		       << "  eval       run JavaScript in the page; bare expressions are auto-wrapped\n"
		       << "             in return(...), scripts with an explicit return pass through.\n"
		       << "             Quote multi-word scripts: nav <url> eval \"document.title\"\n";
	}
	void Execute(const Vector<String>& args) override {
		Vector<String> pos;
		for(const String& a : args) {
			//Visibility now comes from the process-wide IsHeadedMode()/IsHeadlessMode()
			//ruling (visible by default); legacy --headed tokens are accepted and ignored,
			//--headless opts into the old invisible behavior.
			if (a == "--headed" || a == "--headless") continue;
			pos.Add(a);
		}
		if (pos.GetCount() < 1) { ShowHelp(); return; }

		try {
			AriaNavigator nav;
			if (!nav.ConnectToSession()) {
				Cout() << "Starting new browser session...\n";
				//Dedicated automation profile per Seppo ruling 2026-12-27.
				nav.StartSession("firefox", IsHeadlessMode(), true, GetAutomationProfilePath());
			}
			Cout() << "Navigated to " << pos[0] << ". Waiting for load...\n";
			nav.Navigate(pos[0]);
			Sleep(5000);

			if (pos.GetCount() >= 3 && pos[1] == "eval") {
				//Rejoin every remaining token so unquoted multi-word scripts survive;
				//properly quoted scripts already arrive as one intact token.
				String js = pos[2];
				for (int i = 3; i < pos.GetCount(); i++)
					js << " " << pos[i];
				Cout() << "Evaluating: " << js << "\n";
				Value res = nav.Eval(js);
				//geckodriver's execute/sync only yields values from scripts containing an
				//explicit 'return'; a bare expression evaluates to JSON null, which parses
				//into a Null (not Void) Value — result-sniffing proved unreliable, so wrap
				//return-less scripts up front based on the script text alone.
				if (js.Find("return") < 0)
					res = nav.Eval("return (" + js + ");");
				if (res.IsVoid() || IsNull(res))
					Cout() << "Result: (null)\n";
				else if (res.Is<String>())
					Cout() << "Result: " << (String)res << "\n";
				else
					Cout() << "Result: " << AsString(res) << "\n";
			}
		} catch (const Exc& e) {
			Cerr() << "Navigator Error: " << e << "\n";
		}
	}
};

struct DiscordCommand : Command {
	String GetName() const override { return "discord"; }
	Vector<String> GetAliases() const override { return {"d"}; }
	String GetDescription() const override { return "Discord interactions"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI discord [scrape]\n";
	}
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() > 0 && args[0] == "scrape") {
			AriaNavigator navigator;
			EnsureSession(navigator);
			SiteManager sm;
			DiscordScraper scraper(navigator, sm);
			Cout() << "Refreshing Discord...\n";
			if (scraper.Refresh()) {
				Cout() << "✓ Discord data refreshed.\n";
			} else {
				Cerr() << "Error: Discord refresh failed.\n";
			}
		} else {
			ShowHelp();
		}
	}
};

struct GoogleMessagesCommand : Command {
	String GetName() const override { return "messages"; }
	Vector<String> GetAliases() const override { return {"msg", "sms"}; }
	String GetDescription() const override { return "Google Messages interaction"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI messages [list]\n";
	}
	void Execute(const Vector<String>& args) override {
		SiteManager sm;
		Value data = sm.GetSiteData("google_messages", "messages");
		if (data.Is<ValueArray>()) {
			ValueArray va = data;
			Cout() << "Recent Google Messages:\n";
			for(int i = 0; i < min(va.GetCount(), 10); i++) {
				ValueMap m = va[i];
				Cout() << "[" << m["sender"] << "] " << m["text"] << " (" << m["time"] << ")\n";
			}
		} else {
			Cout() << "No Google Messages data available. Run scrape in Hub first.\n";
		}
	}
};

struct ForexCommand : Command {
	String GetName() const override { return "forex"; }
	Vector<String> GetAliases() const override { return {"fx"}; }
	String GetDescription() const override { return "Forex data and interactions"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI forex <subcommand> [--force]\n\n"
		       << "subcommands:\n"
		       << "  scrape        Run all forex scrapers (FF, Investing, Oanda)\n"
		       << "  calendar      List economic calendar events\n"
		       << "  export [dir]  Write calendar events as one CSV per ISO week (default: ./exports)\n"
		       << "  trades        List recent trades\n"
		       << "  brokers <country>  Scrape + list broker spreads for a country (D13)\n"
		       << "  solo [poll <ahead_min> [cadence_sec]] | <event-id|url>...  T4 solo-page detail\n"
		       << "  market [N]     Fetch FF /market instrument catalog + show top-N relevance ranking (T7)\n"
		       << "  rank [N]       Show top-N relevance ranking from stored data only (no navigation)\n"
		       << "  backfill <YYYY-MM-DD> [YYYY-MM-DD] [--dry-run]\n"
		       << "                  T9: pull historical ?week= windows into the event store;\n"
		       << "                  resumable via sidecar watermark; ~8 s per week window\n"
		       << "  rates         Show live exchange rates\n\n"
		       << "options:\n"
		       << "  --force, -f   Force download even if data exists\n";
	}
	
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() == 0) { ShowHelp(); return; }
		
		bool force = false;
		Vector<String> sub_args;
		for(const String& a : args) {
			if (a == "--force" || a == "-f") force = true;
			else sub_args.Add(a);
		}
		
		if (sub_args.GetCount() == 0) { ShowHelp(); return; }
		String sub = sub_args[0];
		
		AriaNavigator navigator;
		EnsureSession(navigator);
		SiteManager sm;
		ForexScraper scraper(navigator, sm);
		if (force) scraper.SetForce(true);
		
		if (sub == "scrape") {
			Cout() << "Starting Forex Scrape...\n";
			scraper.ScrapeAll();
			Cout() << "✓ Forex scrape complete.\n";
		}
		else if (sub == "calendar") {
			scraper.Load();
			const auto& events = scraper.GetManager().events;
			Cout() << "Forex Calendar Events (" << events.GetCount() << "):\n";
			for(int i = 0; i < events.GetCount(); i++) {
				const auto& e = events[i];
				Cout() << "--------------------------------------------------\n";
				Cout() << "Time:     " << e.time << " [" << e.currency << "]\n";
				Cout() << "Event:    " << e.name << " (" << e.impact << ")\n";
				Cout() << "Actual:   " << e.actual << " / Forecast: " << e.forecast << " / Prev: " << e.previous << "\n";
			}
		}
		else if (sub == "export") {
			scraper.Load();
			String dir = sub_args.GetCount() > 1 ? sub_args[1] : String("exports");
			Vector<String> written;
			String err;
			if(FFWriteWeeklyCalendarCsv(dir, scraper.GetManager().events, written, err)) {
				Cout() << "Exported " << written.GetCount() << " weekly CSV file(s) to " << dir << ":\n";
				for(int i = 0; i < written.GetCount(); i++)
					Cout() << "  " << written[i] << "\n";
			}
			else {
				Cerr() << "Export failed: " << err << "\n";
			}
		}
		else if (sub == "rates") {
			scraper.Load();
			const auto& rates = scraper.GetManager().rates;
			Cout() << "Live Exchange Rates (Oanda):\n";
			Cout() << "Pair         Bid        Ask        Updated\n";
			Cout() << "--------------------------------------------------\n";
			for(int i = 0; i < rates.GetCount(); i++) {
				const auto& r = rates[i];
				// Same Format()-cannot-render-Time rule as the T7 rank rows:
				// stream the timestamp instead of passing it as %s.
				Cout() << Format("%-12s %-10.5f %-10.5f ", r.symbol, r.bid, r.ask)
				       << r.updated << "\n";
			}
		}
		else if (sub == "trades") {
			scraper.Load();
			const auto& trades = scraper.GetManager().trades;
			Cout() << "Recent Trades (ForexFactory):\n";
			for(int i = 0; i < trades.GetCount(); i++) {
				const auto& t = trades[i];
				Cout() << "[" << t.time << "] " << t.user << ": " << t.type << " " << t.symbol << " @ " << t.price << "\n";
			}
		}
		else if (sub == "brokers") {
			if(sub_args.GetCount() < 2) {
				Cerr() << "usage: AriaCLI forex brokers <country>\n"
				       << "  e.g. 'finland', 'usa' — country slug from the FF /brokers page\n";
				return;
			}
			String country = sub_args[1];
			scraper.Load();
			bool ok = scraper.ScrapeFFBrokerSpreads(country);
			scraper.Store();
			const auto& brokers = scraper.GetManager().brokers;
			// Same normalization the scraper applied when storing rows.
			String want = ToLower(country.ToWString()).ToString();
			int shown = 0, total = 0;
			for(int i = 0; i < brokers.GetCount(); i++) {
				if(brokers[i].country != want) continue;
				total++;
				if(shown++ >= 5) continue;
				const BrokerSpread& b = brokers[i];
				Cout() << "--------------------------------------------------\n";
				Cout() << b.name << " (" << b.slug << ")  updated " << b.updated << "\n";
				Cout() << "  leverage=" << b.max_leverage << "  platforms=" << b.platforms
				       << "  commission=" << b.commission << "\n";
				Cout() << "  spreads:";
				for(int j = 0; j < b.spreads.GetCount(); j++) {
					String pname = b.spreads.GetKey(j);
					Cout() << " " << Format(" %s=%.2f", pname, b.spreads[j]);
					const double *ap = b.addons.FindPtr(pname);
					if(ap && *ap > 0)
						Cout() << Format("(+$%.2f)", *ap);
				}
				Cout() << "\n";
			}
			Cout() << "\nCountry '" << want << "': " << total << " broker row(s)"
			       << (ok ? "" : "  [WARNING: scrape incomplete]") << "\n";
		}
		else if (sub == "solo") {
			scraper.Load();

			// Shared snapshot printer for one stored T4 capture.
			auto ShowSnapshot = [&](const String& key) {
				const ForexSoloSnapshot *sp = scraper.GetManager().solos.FindPtr(key);
				if(!sp) {
					Cerr() << "No stored solo snapshot under '" << key << "'.\n";
					return;
				}
				Cout() << "--------------------------------------------------\n";
				Cout() << "Event:    " << sp->event_id << " (ebase " << sp->ebase_id << ")"
				       << "  [" << sp->impact << "] " << sp->time_label << "\n";
				Cout() << "Dateline: " << sp->dateline << "  captured " << sp->ts << "\n";
				Cout() << "Actual:   " << sp->actual << " / Forecast: " << sp->forecast
				       << " / Prev: " << sp->previous << " / Rev: " << sp->revision << "\n";
				if(!sp->releaser.IsEmpty()) {
					Cout() << "Releaser: " << sp->releaser;
					if(!sp->checker.IsEmpty())
						Cout() << "  checker: " << sp->checker;
					Cout() << "\n";
				}
				if(sp->has_linked_threads)
					Cout() << "(legacy hasLinkedThreads flag set — threads NOT anchor-reachable, see survey §4)\n";
				Cout() << "News (" << sp->news.GetCount() << "):\n";
				for(int i = 0; i < sp->news.GetCount(); i++) {
					const ForexSoloNews& n = sp->news[i];
					int nid = -1;
					String slug;
					FFParseNewsUrl(n.url, nid, slug);
					Cout() << "  [" << (n.comments >= 0 ? Format("%d comm", n.comments) : String("-")) << "] "
					       << n.title_source;
					if(!n.date_text.IsEmpty())
						Cout() << "  (" << n.date_text << ")";
					if(nid >= 0)
						Cout() << "  " << n.url;
					Cout() << "\n";
				}
				Cout() << "Specs (" << sp->specs.GetCount() << "):\n";
				for(int i = 0; i < sp->specs.GetCount(); i++)
					Cout() << "  " << sp->specs.GetKey(i) << ": " << sp->specs[i] << "\n";
				Cout() << "Related Events (" << sp->related_hrefs.GetCount() << "):\n";
				for(int i = 0; i < sp->related_hrefs.GetCount(); i++) {
					String day;
					int rid = -1;
					if(FFParseRelatedHref(sp->related_hrefs[i], day, rid))
						Cout() << "  #" << rid << (day.IsEmpty() ? "" : "  day=" + day) << "\n";
					else
						Cout() << "  " << sp->related_hrefs[i] << "\n";
				}
			};

			if(sub_args.GetCount() >= 2 && sub_args[1] == "poll") {
				if(sub_args.GetCount() < 3) {
					Cerr() << "usage: AriaCLI forex solo poll <ahead_min> [cadence_sec]\n"
					       << "  polls High-impact solo pages whose dateline is within ±window\n"
					       << "  at the given cadence (default 3 s, spec floor 1 s) until now+ahead_min.\n";
					return;
				}
				int ahead = ScanInt(sub_args[2]);
				int cad = sub_args.GetCount() > 3 ? ScanInt(sub_args[3]) : 3;
				if(ahead <= 0) {
					Cerr() << "ahead_min must be a positive number of minutes.\n";
					return;
				}
				int passes = scraper.PollSoloDetails(ahead, 60, cad);
				Cout() << "Polling finished after " << passes << " pass(es).\n";
				// Final-state summaries for every candidate that produced a snapshot.
				const auto& solos = scraper.GetManager().solos;
				for(int i = 0; i < solos.GetCount(); i++)
					ShowSnapshot(solos.GetKey(i));
				scraper.Store();
				return;
			}

			if(sub_args.GetCount() < 2) {
				// Bare 'forex solo': list what is pollable right now (High impact,
				// solo page present, dateline within ±24 h).
				Time now = GetUtcTime();
				Time lo = now + (int64)(-24) * 3600;
				Time hi = now + (int64)24 * 3600;
				const auto& events = scraper.GetManager().events;
				int n = 0;
				Cout() << "Pollable solo-page candidates (High impact, ±24 h window):\n";
				for(int i = 0; i < events.GetCount(); i++) {
					const ForexEvent& e = events[i];
					if(e.source != "ForexFactory" || e.impact != "High") continue;
					if(e.hide_solo_page || e.solo_url.IsEmpty()) continue;
					if(e.time < lo || e.time > hi) continue;
					n++;
					Cout() << "  " << e.id << "  " << e.time << "  [" << e.currency << "] " << e.name
					       << (e.has_linked_threads ? "  (threads-flagged)" : "") << "\n";
				}
				if(n == 0)
					Cout() << "  (none — run 'forex scrape' first or widen the window manually)\n";
				Cout() << "\nusage: AriaCLI forex solo <event-id|url>...   fetch + show snapshots\n"
				       << "       AriaCLI forex solo poll <ahead_min> [cadence_sec]   timed polling\n";
				return;
			}

			// One-shot: each remaining arg is an event id or a full solo URL.
			for(int a = 1; a < sub_args.GetCount(); a++) {
				String arg = sub_args[a];
				bool ok = scraper.ScrapeFFSoloDetail(arg);
				scraper.Store();
				if(!ok)
					continue;
				const ForexEvent *ce = scraper.GetManager().events.FindPtr(arg);
				if(ce)
					ShowSnapshot(arg);
				else if(arg.Find("http") == 0)
					Cout() << "(ad-hoc URL capture stored under its own event id; listing via bare 'forex solo')\n";
			}
		}
		else if (sub == "market" || sub == "rank") {
			scraper.Load();
			if(sub == "market") {
				// T7: catalog refresh only when missing or explicitly forced;
				// 'forex rank' never navigates and reuses whatever is stored.
				if(force || scraper.GetManager().instruments.IsEmpty()) {
					scraper.ScrapeFFMarketInstruments();
					scraper.Store();
				}
				else {
					Cout() << "Instrument catalog present (" << scraper.GetManager().instruments.GetCount()
					       << " rows); using stored data — pass --force to refresh.\n";
				}
			}
			if(scraper.GetManager().instruments.IsEmpty()) {
				Cerr() << "No instrument catalog stored — run 'AriaCLI forex market' first.\n";
				return;
			}
			int n = 15;
			if(sub_args.GetCount() > 1) {
				n = ScanInt(sub_args[1]);
				if(n <= 0)
					n = 15;
			}
			Vector<ForexRelevanceRow> rows = FFMarketRelevance(scraper.GetManager(), GetUtcTime(), n);
			Cout() << "Market Relevance Ranking (top " << rows.GetCount()
			       << "; events within +/-48 h, score = 0.4*impact + 0.3*rank-weight + 0.3*proximity):\n";
			Cout() << "Score   Rank  Instrument        Class     Best matching event\n";
			Cout() << "---------------------------------------------------------------------------\n";
			for(int i = 0; i < rows.GetCount(); i++) {
				const ForexRelevanceRow& r = rows[i];
				// Time never goes through Format() as %s: this fork renders it
				// "<N/A 's' for type N>" (live-caught in T7 acceptance); stream
				// it with << instead, same rule as FFEventToCsvRow's alpha caveat.
				Cout() << Format("%-7.3f %-5d %-17s %-9s [%s] %s @ ",
				                 r.score, r.rank, r.symbol, r.klass, r.impact, r.event_name)
				       << r.event_time
				       << Format(" (#%s, %d in window)\n", r.event_id, r.in_window);
			}
			if(rows.IsEmpty())
				Cout() << "  (no instrument matched an in-window event — calendar lull?)\n";
		}
		else if (sub == "backfill") {
			// T9: historical ?week= walk. Explicit range REQUIRED (a full-history
			// run is hours of paced navigation — no accidental multi-hour launches).
			scraper.Load();
			bool dry = false;
			Vector<String> pos;
			for(int i = 1; i < sub_args.GetCount(); i++) {
				if(sub_args[i] == "--dry-run")
					dry = true;
				else
					pos.Add(sub_args[i]);
			}
			if(pos.IsEmpty()) {
				Cerr() << "Usage: AriaCLI forex backfill <YYYY-MM-DD> [YYYY-MM-DD] [--dry-run]\n";
				return;
			}
			Time t_from, t_to;
			if(!FFParseISODate(pos[0], t_from)) {
				Cerr() << "Bad from-date [" << pos[0] << "] — expected strict YYYY-MM-DD.\n";
				return;
			}
			if(pos.GetCount() > 1) {
				if(!FFParseISODate(pos[1], t_to)) {
					Cerr() << "Bad to-date [" << pos[1] << "] — expected strict YYYY-MM-DD.\n";
					return;
				}
			}
			else {
				t_to = GetUtcTime(); // default: backfill up to now
			}
			scraper.BackfillFFCalendar(t_from, t_to, dry);
		}
		else {
			ShowHelp();
		}
	}
};

struct ServeCommand : Command {
	String GetName() const override { return "serve"; }
	Vector<String> GetAliases() const override { return {"server"}; }
	String GetDescription() const override { return "Dataset server: cached broker spreads as JSON over HTTP"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI serve <port> [country,country,...]\n\n"
		       << "Serves the cached D13 broker-spread dataset as JSON:\n"
		       << "  GET  /brokers/<country>/spreads      full envelope for one country\n"
		       << "  GET  /health                         status + row/schedule counts\n"
		       << "  GET|POST /admin/interval?country=<c>&seconds=<60..86400>\n"
		       << "  GET|POST /admin/refresh?country=<c>  queue an immediate scrape\n\n"
		       << "Default refresh interval is hourly per country; clients may change it\n"
		       << "at runtime and request on-demand refreshes. A comma-separated country\n"
		       << "list preloads schedule entries (each scrapes once immediately, then on\n"
		       << "its interval). Single-threaded cooperative loop: one scrape step at a\n"
		       << "time, requests served from cache in between. Runs until Ctrl-C.\n";
	}

	void Execute(const Vector<String>& args) override {
		int port = 8090;
		if(args.GetCount() > 0) {
			const String& ps = args[0];
			bool digits = !ps.IsEmpty();
			for(int i = 0; i < ps.GetLength(); i++)
				if(!IsDigit(ps[i])) { digits = false; break; }
			if(!digits) { Cerr() << "serve: port must be numeric\n"; return; }
			port = ScanInt(ps.Begin());
		}
		if(port <= 0 || port > 65535) { Cerr() << "serve: port out of range\n"; return; }

		AriaNavigator navigator;
		EnsureSession(navigator);
		SiteManager sm;
		ForexScraper scraper(navigator, sm);
		scraper.Load();
		DatasetServer server(scraper.GetManager());
		if(!server.Listen(port))
			return;

		if(args.GetCount() > 1) {
			String list = args[1];
			int start = 0;
			for(int i = 0; ; i++) {
				if(i < list.GetLength() && list[i] != ',')
					continue;
				String c = TrimBoth(list.Mid(start, i - start));
				start = i + 1;
				if(!c.IsEmpty()) {
					server.ScheduleFor(c);
					Cout() << "Scheduled country: " << c << "\n";
				}
				if(i == list.GetLength())
					break;
			}
		}
		else {
			Cout() << "No preload countries; add them via /admin/refresh or /admin/interval.\n";
		}
		Cout() << "Serving on port " << port << ". Ctrl-C to stop.\n";
		for(;;) {
			server.Pump();
			String due;
			if(server.AnyDue(GetUtcTime(), due)) {
				Cout() << "Schedule due: " << due << " [" << server.DescribeSchedules() << "]\n";
				bool ok = scraper.ScrapeFFBrokerSpreads(due);
				scraper.Store();
				server.MarkRun(due, GetUtcTime());
				if(!ok)
					Cerr() << "Scrape failed for " << due << "; will retry per schedule.\n";
			}
			Sleep(200);
		}
	}
};

struct FacebookCommand : Command {
	String GetName() const override { return "facebook"; }
	Vector<String> GetAliases() const override { return {"fb"}; }
	String GetDescription() const override { return "Facebook data and interactions"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI facebook <subcommand> [args]\n\n"
		       << "subcommands:\n"
		       << "  scrape             Run all FB scrapers (feed, profile, friends)\n"
		       << "  friends            List current friends from DB\n"
		       << "  friend-feed <idx>  Dump latest feed for friend at index <idx>\n";
	}
	
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() == 0) { ShowHelp(); return; }
		String sub = args[0];
		
		AriaNavigator navigator;
		SiteManager sm;
		FacebookScraper scraper(navigator, sm);
		
		if (sub == "scrape") {
			EnsureSession(navigator);
			Cout() << "Starting Facebook Scrape...\n";
			scraper.ScrapeAll();
			Cout() << "✓ Facebook scrape complete.\n";
		}
		else if (sub == "friends") {
			scraper.Load();
			const auto& friends = scraper.GetManager().friends;
			Cout() << "Facebook Friends (" << friends.GetCount() << "):\n";
			for(int i = 0; i < friends.GetCount(); i++) {
				Cout() << "[" << i << "] " << friends[i].name << "\n";
			}
		}
		else if (sub == "friend-feed") {
			if (args.GetCount() < 2) { Cout() << "Error: Friend index required.\n"; return; }
			int idx = ScanInt(args[1]);
			scraper.Load();
			const auto& friends = scraper.GetManager().friends;
			if (idx >= 0 && idx < friends.GetCount()) {
				EnsureSession(navigator);
				Cout() << "Scraping feed for " << friends[idx].name << " (" << friends[idx].profile_url << ")...\n";
				scraper.ScrapeFriendFeed(friends[idx].profile_url);
				Cout() << "✓ Feed scraped.\n";
			} else {
				Cout() << "Error: Invalid friend index.\n";
			}
		}
		else {
			ShowHelp();
		}
	}
};

struct YouTubeCommand : Command {
	String GetName() const override { return "youtube"; }
	String GetDescription() const override { return "YouTube data and interactions"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI youtube <subcommand> [args]\n\n"
		       << "subcommands:\n"
		       << "  scrape             Scrape feed and studio analytics\n"
		       << "  videos             List extracted videos\n"
		       << "  comments <url>     Scrape comments for a video URL\n";
	}
	
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() == 0) { ShowHelp(); return; }
		String sub = args[0];
		
		AriaNavigator navigator;
		SiteManager sm;
		YouTubeScraper scraper(navigator, sm);
		
		if (sub == "scrape") {
			EnsureSession(navigator);
			Cout() << "Starting YouTube Scrape...\n";
			scraper.ScrapeAll();
			Cout() << "✓ YouTube scrape complete.\n";
		}
		else if (sub == "videos") {
			scraper.Load();
			const auto& videos = scraper.GetManager().videos;
			Cout() << "YouTube Videos (" << videos.GetCount() << "):\n";
			for(int i = 0; i < videos.GetCount(); i++) {
				Cout() << "[" << i << "] " << videos[i].title << " by " << videos[i].author << " (" << videos[i].views << ")\n";
			}
		}
		else if (sub == "comments") {
			if (args.GetCount() < 2) { Cout() << "Error: Video URL required.\n"; return; }
			EnsureSession(navigator);
			scraper.ScrapeComments(args[1]);
			Cout() << "✓ Comments scraped.\n";
		}
		else {
			ShowHelp();
		}
	}
};

struct VaultCommand : Command {
	String GetName() const override { return "vault"; }
	String GetDescription() const override { return "Manage credentials in the secure vault"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI vault <subcommand> [args]\n\n"
		       << "subcommands:\n"
		       << "  set <key> <val>    Set a credential (e.g., facebook:email)\n"
		       << "  get <key>          Get a credential value\n"
		       << "  list               List all keys\n"
		       << "  remove <key>       Remove a key\n";
	}
	
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() == 0) { ShowHelp(); return; }
		String sub = args[0];
		CredentialManager cm;
		
		if (sub == "set" && args.GetCount() >= 3) {
			cm.SetCredential(args[1], args[2]);
			Cout() << "✓ Credential set.\n";
		}
		else if (sub == "get" && args.GetCount() >= 2) {
			Cout() << cm.GetCredential(args[1]) << "\n";
		}
		else if (sub == "list") {
			for (const auto& k : cm.ListKeys()) Cout() << "- " << k << "\n";
		}
		else if (sub == "remove" && args.GetCount() >= 2) {
			if (cm.RemoveCredential(args[1])) Cout() << "✓ Removed.\n";
			else Cout() << "Error: Key not found.\n";
		}
		else {
			ShowHelp();
		}
	}
};

//Shared "--key value" / "--flag" option parser: options land in `opts` with the
//dashes stripped (ListingScorerConfig::FromArgs expects dashless keys), anything
//else is positional. Quoted values arrive intact via CommandLine() quoting.
static void ParseCliOpts(const Vector<String>& args, VectorMap<String, String>& opts, Vector<String>& pos) {
	for (int i = 0; i < args.GetCount(); i++) {
		const String& a = args[i];
		if (a.GetLength() > 2 && a[0] == '-' && a[1] == '-') {
			String key = a.Mid(2);
			bool has_value = (i + 1 < args.GetCount()) &&
				!(args[i + 1].GetLength() > 1 && args[i + 1][0] == '-');
			opts.Put(key, has_value ? args[++i] : String(""));
		}
		else {
			pos.Add(a);
		}
	}
}

//Line splitter + counter (fork has no String::GetLineCount / FindNL usage here).
static void SplitJsonlLines(const String& src, Vector<String>& out) {
	out.Clear();
	String cur;
	for (int i = 0; i < src.GetLength(); i++) {
		char c = src[i];
		if (c == '\n') { out.Add(cur); cur.Clear(); }
		else if (c != '\r') cur.Cat(c);
	}
	if (!cur.IsEmpty()) out.Add(cur);
}

struct NettiautoCommand : Command {
	String GetName() const override { return "nettiauto"; }
	String GetDescription() const override { return "Nettiauto.com bounded search scraping (list -> ad pages)"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI nettiauto <subcommand> [options]\n\n"
		       << "subcommands:\n"
		       << "  search   create a search run and collect its result pages\n"
		       << "  details  visit individual ad pages of a run, extract detail records\n"
		       << "  enrich   offline: backfill engine_disp_l/mileage_km from stored raw HTML\n"
		       << "           (writes <run>/details-enriched.jsonl; no browser needed)\n"
		       << "  status   show the latest (or given) run without touching the browser\n\n"
		       << "search options (criterion form fields):\n"
		       << "  --vehicleType CAR|VAN|TRUCK ... --make 79 --model corolla --bodyType SEDAN\n"
		       << "  --fuelType DIESEL --gearType MANUAL --yearFrom 1995 --priceTo 5000\n"
		       << "  --pages N        max result pages to fetch (default 5)\n"
		       << "  --output DIR     output root (default ~/.aria/nettiauto)\n"
		       << "details options:\n"
		       << "  --ads N          max ad pages this invocation (default 50)\n"
		       << "  --run DIR        run dir (default: LATEST)\n"
		       << "  --output DIR     output root when no --run given\n\n"
		       << "Storage: <root>/runs/<stamp>_<hash>/raw/*.html (byte-exact) plus\n"
		       << "listings.jsonl / details.jsonl. Every step is resumable.\n";
	}
	void Execute(const Vector<String>& args) override {
		if (args.GetCount() == 0) { ShowHelp(); return; }
		String sub = args[0];
		Vector<String> rest;
		for (int i = 1; i < args.GetCount(); i++) rest.Add(args[i]);
		VectorMap<String, String> opts;
		Vector<String> pos;
		ParseCliOpts(rest, opts, pos);

		String output_dir = opts.Find("output") >= 0 ? opts.Get("output", "") : String();

		if (sub == "status") {
			AriaNavigator navigator;
			SiteManager sm;
			NettiautoScraper scraper(navigator, sm, output_dir);
			String run = opts.Find("run") >= 0 && !opts.Get("run", "").IsEmpty()
			           ? opts.Get("run", "") : scraper.GetLatestRun();
			if (run.IsEmpty()) {
				Cout() << "No runs recorded under " << scraper.GetOutputRoot() << "\n";
				return;
			}
			Cout() << "Run: " << run << "\n";
			String meta = LoadFile(AppendFileName(run, "meta.json"));
			if (!meta.IsEmpty()) Cout() << meta << "\n";
			String listings = AppendFileName(run, "listings.jsonl");
			if (FileExists(listings)) {
				Vector<String> ll;
				SplitJsonlLines(LoadFile(listings), ll);
				Cout() << "listings.jsonl lines: " << ll.GetCount() << "\n";
			}
			String details = AppendFileName(run, "details.jsonl");
			if (FileExists(details)) {
				Vector<String> dl;
				SplitJsonlLines(LoadFile(details), dl);
				Cout() << "details.jsonl lines: " << dl.GetCount() << "\n";
			}
			return;
		}

		if (sub == "enrich") {
			AriaNavigator navigator;
			SiteManager sm;
			NettiautoScraper scraper(navigator, sm, output_dir);
			String run = opts.Find("run") >= 0 && !opts.Get("run", "").IsEmpty()
			           ? opts.Get("run", "") : scraper.GetLatestRun();
			if (run.IsEmpty()) { Cerr() << "Error: no run found (use --run DIR)\n"; return; }
			Value res = NettiautoScraper::EnrichRun(run);
			Cout() << AsJSON(res) << "\n";
			return;
		}

		if (sub != "search" && sub != "details") { ShowHelp(); return; }

		AriaNavigator navigator;
		EnsureSession(navigator);
		SiteManager sm;
		NettiautoScraper scraper(navigator, sm, output_dir);

		if (sub == "search") {
			ValueMap criteria;
			int pages = opts.Find("pages") >= 0 ? ScanInt(opts.Get("pages", "").Begin()) : 5;
			if (pages <= 0) pages = 5;
			for (int i = 0; i < opts.GetCount(); i++) {
				String k = opts.GetKey(i);
				if (k == "pages" || k == "output") continue;
				if (!NettiautoScraper::IsCriterionKey(k)) {
					Cerr() << "Warning: ignoring unknown criterion '--" << k << "'\n";
					continue;
				}
				criteria.Set(k, opts.Get(k, ""));
			}
			String run = scraper.CreateRun(criteria);
			if (run.IsEmpty()) { Cerr() << "Error: could not create search run\n"; return; }
			Cout() << "Run created: " << run << "\n";
			Value res = scraper.ScrapeListings(run, pages);
			Cout() << AsJSON(res) << "\n";
		}
		else { // details
			String run = opts.Find("run") >= 0 && !opts.Get("run", "").IsEmpty()
			           ? opts.Get("run", "") : scraper.GetLatestRun();
			if (run.IsEmpty()) { Cerr() << "Error: no run found (use --run DIR or run 'search' first)\n"; return; }
			int ads = opts.Find("ads") >= 0 ? ScanInt(opts.Get("ads", "").Begin()) : 50;
			if (ads <= 0) ads = 50;
			Value res = scraper.ScrapeDetails(run, ads);
			Cout() << AsJSON(res) << "\n";
		}
	}
};

//Generic scoring/reporting over any JSONL listing file (source-agnostic per
//Seppo 2026-12-28: Nettiauto is just one producer of the record shape).
struct RateCommand : Command {
	String GetName() const override { return "rate"; }
	String GetDescription() const override { return "Score & rank JSONL listings into an HTML report"; }
	void ShowHelp() const override {
		Cout() << "usage: AriaCLI rate <file.jsonl> [options]\n\n"
		       << "scorers (weights in parens; --score selects):\n"
		       << "  sleep(.25) km(.17) condition(.17) distance(.15)\n"
		       << "  speeduino(.08) power-weight(.07) katsastus(.07) fuel(.04)\n"
		       << "  | rust = legacy keyword guesser\n"
		       << "  --score km,condition,distance,sleep,power,katsastus,speeduino,fuel|all\n"
		       << "  --ref Oulu | \"65.0121,25.4667\"   reference point (default Oulu)\n"
		       << "  --radius-km N        distance score decays linearly to 0 (default 600)\n"
		       << "  --places FILE         JSON {\"name\": [lat, lon], ...} centroid overrides\n"
		       << "  --katsastettu any     drop the hard inspection-evidence requirement\n"
		       << "  --top N               limit ranked rows shown on stdout (report keeps all)\n"
		       << "  --out FILE.html       report path (default ~/.aria/reports/rate-<stamp>.html)\n";
	}
	void Execute(const Vector<String>& args) override {
		VectorMap<String, String> opts;
		Vector<String> pos;
		ParseCliOpts(args, opts, pos);
		if (pos.IsEmpty()) { ShowHelp(); return; }
		String file = pos[0];
		if (!FileExists(file)) { Cerr() << "Error: no such file: " << file << "\n"; return; }

		Vector<ValueMap> recs;
		int junk = 0;
		Vector<String> jsonl_lines;
		SplitJsonlLines(LoadFile(file), jsonl_lines);
		for (int li = 0; li < jsonl_lines.GetCount(); li++) {
			const String& jl = jsonl_lines[li];
			if (jl.IsEmpty()) continue;
			Value v = ParseJSON(jl.Begin());
			if (v.Is<ValueMap>()) recs.Add((ValueMap)v);
			else junk++;
		}
		if (recs.IsEmpty()) { Cerr() << "Error: no parsable JSONL records in " << file << "\n"; return; }
		if (junk) Cerr() << "Warning: skipped " << junk << " unparsable lines\n";

		ListingScorerConfig cfg = ListingScorerConfig::FromArgs(opts);
		String stamp = FormatTime(GetSysTime(), "YYYY-MM HH:mm:ss");
		int now_y = ScanInt(stamp.Left(4));
		int now_m = ScanInt(stamp.Mid(5, 2));

		Vector<int> order;
		int excluded_count = 0;
		String excluded_reason;
		CS::RankRecords(recs, cfg, order, excluded_count, excluded_reason);

		int top = opts.Find("top") >= 0 ? ScanInt(opts.Get("top", "").Begin()) : 30;
		String html = CS::BuildReportHtml(recs, order, excluded_count, excluded_reason, cfg, file, 0);
		String out_path = opts.Find("out") >= 0 && !opts.Get("out", "").IsEmpty()
		                ? opts.Get("out", "")
		                : AppendFileName(GetHomeDirFile(".aria/reports"),
		                  FormatTime(GetSysTime(), "YYYYMMDD_HHMMss") + "_rate.html");
		RealizeDirectory(GetHomeDirFile(".aria/reports"));
		SaveFile(out_path, html);

		// Stdout summary: the ranking itself.
		Cout() << "Records: " << recs.GetCount() << "  excluded(no evidence): " << excluded_count;
		if (!excluded_reason.IsEmpty()) Cout() << "  (" << excluded_reason << ")";
		Cout() << "\nRef: " << cfg.ref_place;
		if (cfg.have_ref_coords) Cout() << Format(" (%.4f, %.4f)", cfg.ref_lat, cfg.ref_lon);
		Cout() << "\n";
		int shown = order.GetCount();
		if (top > 0 && top < shown) shown = top;
		for (int i = 0; i < shown; i++) {
			ValueMap& r = recs[order[i]];
			String title = r["title"].Is<String>() ? (String)r["title"] : "?";
			String brand = r["brand"].Is<String>() ? (String)r["brand"] : "";
			String model = r["model"].Is<String>() ? (String)r["model"] : "";
			double overall = r["score_overall"].IsNull() ? -1 : (double)r["score_overall"];
			if (!r["excluded"].IsNull())
				Cout() << Format("%3d. EXCLUDED  %s %s %d\n", i + 1, brand, model,
					r["year"].IsNull() ? 0 : (int)(double)r["year"]);
			else
				Cout() << Format("%3d. %.2f  %s %s %d  %s\n", i + 1, overall < 0 ? 0.0 : overall,
					brand, model, r["year"].IsNull() ? 0 : (int)(double)r["year"],
					title);
		}
		Cout() << "Report: " << out_path << "\n";
	}
};

void MainHelp(const Array<Command>& commands) {
	Cout() << "AriaCLI - Browser Automation Command Line Interface\n\n";
	Cout() << "usage: AriaCLI <command> [args]\n\n";
	Cout() << "commands:\n";
	for(int i = 0; i < commands.GetCount(); i++) {
		String n = commands[i].GetName();
		while(n.GetCount() < 12) n << " ";
		Cout() << "  " << n << " " << commands[i].GetDescription() << "\n";
	}
	Cout() << "\nUse 'AriaCLI <command>' for help on a specific command.\n";
}

CONSOLE_APP_MAIN {
	SetConfigName("AriaHub");
	sCommands.Create<NewsCommand>();
	sCommands.Create<NavigatorCommand>();
	sCommands.Create<DiscordCommand>();
	sCommands.Create<GoogleMessagesCommand>();
	sCommands.Create<ForexCommand>();
	sCommands.Create<ServeCommand>();
	sCommands.Create<FacebookCommand>();
	sCommands.Create<YouTubeCommand>();
	sCommands.Create<VaultCommand>();
	sCommands.Create<ScriptCommand>();
	sCommands.Create<NettiautoCommand>();
	sCommands.Create<RateCommand>();
	
	const Vector<String>& raw_args = CommandLine();
	if (raw_args.GetCount() == 0) {
		MainHelp(sCommands);
		return;
	}
	
	//CommandLine() already honours quotes per-argument; passing the vector straight through
	//avoids a lossy join+resplit roundtrip that shredded arguments containing spaces.
	ExecuteCommand(raw_args);
}