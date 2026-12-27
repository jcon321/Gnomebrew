#include "quest_journal.h"

#include "quest_data.h"
#include "sidl.h"
#include "sidl_xml.h"
#include "window_manager.h"
#include "world_client.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace
{
	using namespace QuestData;
	using QuestPages::Player;

	constexpr const char *Heading = "#FFD060", *Phrase = "#FFFF80", *Speech = "#C8C8C8", *Reward = "#80FF80", *Condition = "#FFB070",
						  *Faint = "#909090", *Good = "#00FF00", *Bad = "#FF4040";
	constexpr const char *Br = "<BR>", *Indent = "&nbsp;&nbsp;&nbsp;";
	constexpr const char *Unknown = "neither the scripts nor the database say where it's from";
	constexpr size_t MaxFound = 100, MaxSteps = 80, MaxHandIns = 40;

	std::string Lower(std::string s)
	{
		for (char &c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}
	std::string Escaped(const std::string &text)
	{
		std::string out;
		for (char c : text)
			out += c == '<' ? "&LT;" : c == '>' ? "&GT;" : c == '&' ? "&AMP;" : std::string(1, c);
		return out;
	}
	std::string Colored(const char *color, const std::string &stml) { return std::string("<c \"") + color + "\">" + stml + "</c>"; }
	std::string Link(const std::string &address, const std::string &text)
	{
		return "<a WNDNOTIFY=\"0,quest " + address + "\">" + Escaped(text) + "</a>";
	}
	std::string Title(const std::string &text) { return "<F \"4\">" + Colored(Heading, Escaped(text)) + "</F>" + Br; }
	std::string Section(const std::string &text) { return Br + Colored(Heading, Escaped(text)) + Br; }

	std::vector<std::string> Split(const std::string &text, char by)
	{
		std::vector<std::string> out;
		std::istringstream in(text);
		for (std::string part; std::getline(in, part, by);)
			if (!part.empty())
				out.push_back(part);
		return out;
	}

	// "45x2", "6|7": so many of any of them.
	struct Slot
	{
		std::vector<int> items;
		int count = 1;
	};
	struct Wants
	{
		std::vector<Slot> slots;
		int copper = 0;
	};
	Wants ReadWants(const char *text)
	{
		Wants out;
		for (const std::string &part : Split(text, ' ')) {
			if (part[0] == '$') {
				out.copper = std::atoi(part.c_str() + 1);
				continue;
			}
			Slot slot;
			const size_t times = part.find('x');
			if (times != std::string::npos)
				slot.count = std::atoi(part.c_str() + times + 1);
			for (const std::string &id : Split(part.substr(0, times), '|'))
				slot.items.push_back(std::atoi(id.c_str()));
			out.slots.push_back(std::move(slot));
		}
		return out;
	}
	std::vector<int> ReadIds(const char *text)
	{
		std::vector<int> out;
		for (const std::string &part : Split(text, ' '))
			out.push_back(std::atoi(part.c_str()));
		return out;
	}

	// The tables' strings read, and who wants and gives what. Made once, for the first page.
	struct Index
	{
		struct StepItems
		{
			Wants wants;
			std::vector<int> gives;
		};
		std::vector<StepItems> steps;
		std::vector<StepItems> recipes; // takes, and makes
		std::unordered_map<int, std::vector<int>> wanted_by, given_by; // item: steps
		std::unordered_map<int, std::vector<int>> named_by;            // an ingredient: the steps that tell of it
		std::unordered_map<int, std::vector<int>> taken_by, made_by;   // item: recipes
		std::vector<std::pair<int, int>> npc_steps;                    // NPC: its first step, and past its last
		std::set<int> finals; // the rewards of a hand-in, nothing more to be had for them

		Index()
		{
			npc_steps.assign(Npcs().size(), {0, 0});
			auto note = [](std::unordered_map<int, std::vector<int>> &map, int item, int at) {
				std::vector<int> &list = map[item];
				if (list.empty() || list.back() != at)
					list.push_back(at);
			};
			for (const Step &step : Steps()) {
				const int at = static_cast<int>(steps.size());
				if (npc_steps[step.npc].second == 0)
					npc_steps[step.npc].first = at;
				npc_steps[step.npc].second = at + 1;
				steps.push_back({ReadWants(step.wants), ReadIds(step.gives)});
				for (const Slot &slot : steps.back().wants.slots)
					for (int item : slot.items)
						note(wanted_by, item, at);
				for (int item : steps.back().gives)
					note(given_by, item, at);
				for (int item : ReadIds(step.names))
					note(named_by, item, at);
			}
			for (const Recipe &recipe : Recipes()) {
				const int at = static_cast<int>(recipes.size());
				recipes.push_back({ReadWants(recipe.takes), ReadIds(recipe.makes)});
				for (const Slot &slot : recipes.back().wants.slots)
					note(taken_by, slot.items[0], at);
				for (int item : recipes.back().gives)
					note(made_by, item, at);
			}
			for (const auto &[item, givers] : given_by) {
				bool earned = false, more = false;
				for (int step : givers)
					earned |= !steps[step].wants.slots.empty() && !Returned(step, item);
				if (auto wanted = wanted_by.find(item); wanted != wanted_by.end())
					for (int step : wanted->second)
						more |= !steps[step].gives.empty() && !Returned(step, item);
				if (const auto taken = taken_by.find(item); taken != taken_by.end())
					for (int recipe : taken->second)
						more |= Recipes()[recipe].skill[0] == '\0';
				if (earned && !more)
					finals.insert(item);
			}
			for (const Item &item : Items()) // what's made with a quest's kit or pattern
				if (item.kind == Item::Given && !given_by.count(item.id) && made_by.count(item.id))
					finals.insert(item.id);
		}
		// Handed in and given back.
		bool Returned(int step, int item) const
		{
			if (!std::count(steps[step].gives.begin(), steps[step].gives.end(), item))
				return false;
			for (const Slot &slot : steps[step].wants.slots)
				if (std::count(slot.items.begin(), slot.items.end(), item))
					return true;
			return false;
		}
		const std::vector<int> &In(const std::unordered_map<int, std::vector<int>> &map, int item) const
		{
			static const std::vector<int> none;
			auto at = map.find(item);
			return at != map.end() ? at->second : none;
		}
	};
	const Index &Quests()
	{
		static const Index index;
		return index;
	}

	const Item *FindItem(int id)
	{
		const auto items = Items();
		auto at = std::lower_bound(items.begin(), items.end(), id, [](const Item &item, int wanted) { return item.id < wanted; });
		return at != items.end() && at->id == id ? &*at : nullptr;
	}
	// To be had without a quest: more than a drop of one that only a script brings.
	bool Around(const Item &item)
	{
		for (const std::string &line : Split(item.from, '\n'))
			if (line[0] != 'B')
				return true;
		return false;
	}
	std::string ItemName(int id)
	{
		const Item *item = FindItem(id);
		return item ? item->name : "item " + std::to_string(id);
	}
	// The zone answers for ids up to 0x8000; past that they're say links' (Handle_OP_ItemLinkResponse).
	std::string LookLink(int id) { return id > 0 && id <= 0x8000 ? Link("look " + std::to_string(id), "See the item") : ""; }
	std::string ItemRef(int id) // a link, for one that has a page
	{
		return FindItem(id) ? Link("item " + std::to_string(id), ItemName(id)) : Escaped(ItemName(id));
	}
	int FindZone(const std::string &id)
	{
		for (size_t i = 0; i < Zones().size(); ++i)
			if (id == Zones()[i].id)
				return static_cast<int>(i);
		return -1;
	}
	std::string ZoneRef(int zone) { return Link(std::string("zone ") + Zones()[zone].id, Zones()[zone].name); }
	std::string NpcRef(int npc) { return Link("npc " + std::to_string(npc), Npcs()[npc].name); }
	std::string NpcAndZone(int npc) { return NpcRef(npc) + ", " + ZoneRef(Npcs()[npc].zone); }

	std::string Coins(int copper)
	{
		std::string out;
		const std::pair<int, char> units[] = {{copper / 1000, 'p'}, {copper / 100 % 10, 'g'}, {copper / 10 % 10, 's'}, {copper % 10, 'c'}};
		for (const auto &[n, unit] : units)
			if (n > 0)
				out += (out.empty() ? "" : " ") + std::to_string(n) + unit;
		return out;
	}

	// What a list is sorted and lettered by: without its article or a quote.
	std::string SortName(const std::string &name)
	{
		std::string out = Lower(name);
		while (!out.empty() && !std::isalnum(static_cast<unsigned char>(out[0])))
			out.erase(0, 1);
		for (const char *article : {"a ", "an ", "the "})
			if (out.rfind(article, 0) == 0)
				return out.substr(std::string(article).size());
		return out;
	}
	char Letter(const std::string &name)
	{
		const std::string sorted = SortName(name);
		return !sorted.empty() && std::isalpha(static_cast<unsigned char>(sorted[0])) ? static_cast<char>(std::toupper(static_cast<unsigned char>(sorted[0]))) : '#';
	}
	using Entry = std::pair<std::string, std::string>; // a name, and its line
	std::string Sorted(std::vector<Entry> entries)
	{
		for (Entry &entry : entries)
			entry.first = SortName(entry.first);
		std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.first < b.first; });
		std::string out;
		for (const Entry &entry : entries)
			out += entry.second + Br;
		return out;
	}
	std::string Letters(const std::string &list)
	{
		std::string out;
		for (char c : std::string("ABCDEFGHIJKLMNOPQRSTUVWXYZ#"))
			out += Link(list + " " + c, std::string(1, c)) + " ";
		return out;
	}

	// One page being made, for one player.
	class Maker
	{
	public:
		Maker(const Player &player, bool hide) : m_player(player), m_hide(hide) {}

		std::string Make(const std::string &address)
		{
			const size_t space = address.find(' ');
			const std::string what = address.substr(0, space), rest = space == std::string::npos ? "" : address.substr(space + 1);
			const int number = std::atoi(rest.c_str());
			std::string page;
			if (what == "home")
				page = Home();
			else if (what == "item" && FindItem(number))
				page = ItemPage(number);
			else if (what == "steps" && FindItem(number))
				page = StepsPage(number);
			else if (what == "npc" && number >= 0 && number < static_cast<int>(Npcs().size()))
				page = NpcPage(number);
			else if (what == "zone" && FindZone(rest) >= 0)
				page = ZonePage(FindZone(rest));
			else if (what == "zones")
				page = ZoneList();
			else if ((what == "rewards" || what == "wanted" || what == "npcs") && rest.size() == 1)
				page = LetterList(what, rest[0]);
			else if (what == "carried")
				page = Carried();
			else if (what == "find" && !rest.empty())
				page = Found(rest);
			if (m_hidden)
				page = Colored(Faint, "Phrases and rewards are hidden. ") + Link("reveal", "Show them here") + Br + page;
			return page;
		}

	private:
		int Has(const std::map<int, int> &where, const Slot &slot) const
		{
			int n = 0;
			for (int item : slot.items)
				if (auto at = where.find(item); at != where.end())
					n += at->second;
			return n;
		}
		std::string HaveText(const Slot &slot) const
		{
			const int have = Has(m_player.carried, slot), bank = Has(m_player.banked, slot);
			if (have == 0 && bank == 0)
				return "";
			std::string text = "you have " + std::to_string(have) + (slot.count > 1 ? " of " + std::to_string(slot.count) : "");
			if (bank > 0)
				text += ", " + std::to_string(bank) + " in the bank";
			return " " + Colored(have >= slot.count ? Good : Faint, "(" + text + ")");
		}
		std::string WantsText(const Wants &wants, bool have = true) const
		{
			std::string out;
			for (const Slot &slot : wants.slots) {
				out += out.empty() ? "" : " + ";
				if (slot.count > 1)
					out += std::to_string(slot.count) + " x ";
				for (size_t i = 0; i < slot.items.size(); ++i)
					out += (i ? " or " : "") + ItemRef(slot.items[i]);
				if (have)
					out += HaveText(slot);
			}
			if (wants.copper > 0)
				out += (out.empty() ? "" : " + ") + Coins(wants.copper);
			return out;
		}
		std::string GivesText(const std::vector<int> &gives) // for a list: not all of them of one that gives many
		{
			if (m_hide) {
				m_hidden = true;
				return Colored(Faint, "(a reward)");
			}
			std::string out;
			for (size_t i = 0; i < gives.size() && i < 6; ++i)
				out += (i ? ", " : "") + ItemRef(gives[i]);
			return out + (gives.size() > 6 ? " and " + std::to_string(gives.size() - 6) + " more" : "");
		}
		std::string SaysText(const Step &step)
		{
			std::string out;
			for (const std::string &phrase : Split(step.says, '\n')) {
				if (m_hide && Lower(phrase).rfind("hail", 0) != 0) {
					m_hidden = true;
					return Colored(Faint, "(a phrase)");
				}
				out += (out.empty() ? "" : " and ") + Colored(Phrase, "\"" + Escaped(phrase) + "\"");
			}
			return out;
		}

		// The generated texts' {i123} and the rest, and <name>.
		std::string Text(const std::string &text) const
		{
			std::string out, plain;
			auto flush = [&] {
				for (const auto &[from, to] : {std::pair<std::string, std::string>{"<name>", m_player.name.empty() ? "you" : m_player.name},
					     {"<class>", ClassName(static_cast<uint8_t>(m_player.class_id))}, {"<race>", RaceName(static_cast<uint16_t>(m_player.race))}})
					for (size_t at = plain.find(from); at != std::string::npos; at = plain.find(from, at + to.size()))
						plain.replace(at, from.size(), to);
				out += Escaped(plain);
				plain.clear();
			};
			for (size_t i = 0; i < text.size(); ++i) {
				const size_t end = text[i] == '{' ? text.find('}', i) : std::string::npos;
				if (end == std::string::npos) {
					plain += text[i];
					continue;
				}
				flush();
				const std::string value = text.substr(i + 2, end - i - 2);
				const int number = std::atoi(value.c_str());
				switch (text[i + 1]) {
				case 'i': out += ItemRef(number); break;
				case 'n': out += number >= 0 && number < static_cast<int>(Npcs().size()) ? NpcRef(number) : ""; break;
				case 'z':
					if (int zone = FindZone(value); zone >= 0)
						out += ZoneRef(zone);
					break;
				case 'c': out += Colored(number == m_player.class_id ? Good : Bad, ClassName(static_cast<uint8_t>(number))); break;
				case 'l': out += Colored(m_player.level >= number ? Good : Bad, "level " + value + " or higher"); break;
				default: break;
				}
				i = end;
			}
			flush();
			return out;
		}

		// The lines of a step's text of these kinds.
		std::vector<std::string> Lines(const Step &step, const char *kinds) const
		{
			std::vector<std::string> out;
			for (const std::string &line : Split(step.text, '\n'))
				if (std::string(kinds).find(line[0]) != std::string::npos)
					out.push_back(line);
			return out;
		}
		std::string ConditionsText(const Step &step) const
		{
			std::string out;
			for (const std::string &line : Lines(step, "C"))
				out += (out.empty() ? "" : "; ") + Text(line.substr(1));
			return out;
		}

		// "hand in A + B", or what to say, or neither.
		std::string Asked(int at, bool have)
		{
			const Step &step = Steps()[at];
			const Wants &wants = Quests().steps[at].wants;
			std::string out;
			if (step.says[0])
				out = "Say " + SaysText(step);
			if (!wants.slots.empty() || wants.copper > 0)
				out += (out.empty() ? "Hand in " : ", and hand in ") + WantsText(wants, have);
			return out;
		}
		// What comes of it, in a line: the items, or else the coins and experience, or else faction.
		std::string Outcome(int at)
		{
			const Index::StepItems &items = Quests().steps[at];
			if (!items.gives.empty())
				return GivesText(items.gives);
			std::string out;
			for (const std::string &line : Lines(Steps()[at], "XN"))
				out += (out.empty() ? "" : ", ") + Text(line.substr(1));
			return !out.empty() ? out : !Lines(Steps()[at], "F").empty() ? "faction" : "";
		}

		std::string Home()
		{
			std::string page = Title("Quest Journal");
			page += "What the people of Norrath want, and what they give for it." + std::string(Br);
			if (int zone = FindZone(m_player.zone); zone >= 0)
				page += Br + ("Here: " + ZoneRef(zone)) + Br;
			page += Br + Link("carried", "What you carry for a quest") + Br + Link("zones", "All the zones") + Br;
			page += Section("Quests, by their last reward") + Letters("rewards") + Br;
			page += Section("Items somebody wants") + Letters("wanted") + Br;
			page += Section("People") + Letters("npcs") + Br;
			return page;
		}

		std::string ItemPage(int id)
		{
			const Item &item = *FindItem(id);
			const Index &index = Quests();
			std::string page = Title(item.name);
			page += item.kind == Item::Wanted || item.kind == Item::Part ? "QUEST ITEM" : item.kind == Item::Given ? "Quest reward" : "Taken by a recipe";
			page += HaveText({{id}, 1}) + Br;
			if (const std::string look = LookLink(id); !look.empty())
				page += look + Br;
			if (!Around(item) && HasSteps(id))
				page += Link("steps " + std::to_string(id), "All the steps to it") + Br;

			std::string part;
			std::set<std::string> told; // two that read the same (its talk differs) are one here
			for (int at : index.In(index.wanted_by, id)) {
				const std::string outcome = Outcome(at), conditions = ConditionsText(Steps()[at]);
				if (outcome.empty()) // turned away
					continue;
				const std::string lines = NpcAndZone(Steps()[at].npc) + (conditions.empty() ? "" : " " + Colored(Condition, "(" + conditions + ")")) + Br +
					Indent + Asked(at, true) + " " + Colored(Faint, "for") + " " + outcome + Br;
				if (told.insert(lines).second)
					part += lines;
			}
			if (!part.empty())
				page += Section("Wanted by") + part;

			part.clear();
			for (int at : index.In(index.named_by, id)) {
				const std::string lines = NpcAndZone(Steps()[at].npc) + Br + Indent + Asked(at, true) + " " + Colored(Faint, "for") + " " + Outcome(at) + Br;
				if (told.insert(lines).second)
					part += lines;
			}
			if (!part.empty())
				page += Section("An ingredient, says") + part;

			part.clear();
			for (int at : index.In(index.given_by, id)) {
				const std::string conditions = ConditionsText(Steps()[at]), asked = Asked(at, true);
				const std::string lines = NpcAndZone(Steps()[at].npc) + (conditions.empty() ? "" : " " + Colored(Condition, "(" + conditions + ")")) + Br +
					(asked.empty() ? "" : Indent + asked + Br);
				if (told.insert(lines).second)
					part += lines;
			}
			if (!part.empty())
				page += Section("Given by") + part;

			const std::pair<char, const char *> ways[] = {{'D', "Dropped by"}, {'M', "Sold by"}, {'O', "Found"}};
			for (const auto &[kind, title] : ways) {
				part.clear();
				for (const std::string &line : Split(item.from, '\n'))
					if (line[0] == kind || (line[0] == 'B' && kind == 'D'))
						part += Text(line.substr(1)) + Br;
				if (!part.empty())
					page += Section(title) + part;
			}
			part.clear();
			for (int at : index.In(index.made_by, id))
				part += RecipeText(at) + Br;
			if (!part.empty())
				page += Section("Made") + part;
			part.clear();
			for (int at : index.In(index.taken_by, id))
				if (!index.recipes[at].gives.empty())
					part += "For " + ItemRef(index.recipes[at].gives[0]) + ": " + RecipeText(at) + Br;
			if (!part.empty())
				page += Section("Used to make") + part;

			if (!item.from[0] && index.In(index.given_by, id).empty() && index.In(index.made_by, id).empty())
				page += Section("Where it's from") + Colored(Faint, Unknown) + Br;
			if (const std::vector<int> last = LeadsTo(id); !last.empty()) {
				page += Section("Leads to");
				if (m_hide) {
					m_hidden = true;
					page += Colored(Faint, "(a reward)") + std::string(Br);
				}
				else
					for (size_t i = 0; i < last.size() && i < 20; ++i)
						page += Link("steps " + std::to_string(last[i]), ItemName(last[i])) + Br;
			}
			return page;
		}

		std::string RecipeText(int at) const
		{
			const Recipe &recipe = Recipes()[at];
			std::string within;
			for (int id : ReadIds(recipe.in))
				within += (within.empty() ? "" : " or ") + ItemRef(id);
			return WantsText(Quests().recipes[at].wants) + (within.empty() ? "" : ", in " + within) +
			       (recipe.skill[0] ? std::string(" ") + Colored(Condition, "(" + std::string(recipe.skill) + ")") : "");
		}

		std::string NpcPage(int npc)
		{
			const Npc &who = Npcs()[npc];
			std::string page = Title(who.name);
			page += who.where[0] ? Text(who.where) : ZoneRef(who.zone) + Colored(Faint, " (not always there)");
			page += Br;
			std::string also;
			for (int i = 0; i < static_cast<int>(Npcs().size()); ++i)
				if (i != npc && Npcs()[i].zone == who.zone && std::string(Npcs()[i].name) == who.name)
					also += (also.empty() ? "" : ", ") + NpcRef(i);
			if (!also.empty())
				page += "Also: " + also + Br;
			const auto [first, end] = Quests().npc_steps[npc];
			for (int at = first; at < end; ++at) {
				const Step &step = Steps()[at];
				std::string head = Asked(at, true);
				const std::string conditions = ConditionsText(step);
				if (!conditions.empty())
					head += (head.empty() ? "" : " ") + Colored(Condition, "(" + conditions + ")");
				page += Br + (head.empty() ? std::string("Always") : head) + Br;
				for (const std::string &line : Lines(step, "QETGXNF")) {
					const std::string text = Text(line.substr(1));
					switch (line[0]) {
					case 'Q': page += Indent + Colored(Speech, "\"" + text + "\""); break;
					case 'E': page += Indent + Colored(Speech, Escaped(who.name) + " " + text); break;
					case 'T': page += Indent + Colored(Speech, text); break;
					case 'G':
						if (m_hide) {
							m_hidden = true;
							page += Indent + Colored(Faint, "Gives (a reward)");
						}
						else
							page += Indent + Colored(Reward, "Gives ") + text;
						break;
					case 'X': page += Indent + Colored(Reward, text); break;
					case 'F': page += Indent + Colored(Faint, "Faction: " + text); break;
					default: page += Indent + text; break;
					}
					page += Br;
				}
			}
			return page;
		}

		std::string ZonePage(int zone)
		{
			std::string page = Title(Zones()[zone].name);
			std::vector<Entry> entries;
			for (int npc = 0; npc < static_cast<int>(Npcs().size()); ++npc) {
				if (Npcs()[npc].zone != zone)
					continue;
				std::vector<int> gives;
				const auto [first, end] = Quests().npc_steps[npc];
				for (int at = first; at < end; ++at)
					for (int item : Quests().steps[at].gives)
						if (!std::count(gives.begin(), gives.end(), item))
							gives.push_back(item);
				entries.push_back({Npcs()[npc].name, NpcRef(npc) + (gives.empty() ? "" : Colored(Faint, ": ") + GivesText(gives))});
			}
			return page + Br + Sorted(std::move(entries));
		}

		std::string ZoneList()
		{
			std::string page = Title("Zones") + Br;
			for (int zone = 0; zone < static_cast<int>(Zones().size()); ++zone)
				page += ZoneRef(zone) + Br;
			return page;
		}

		std::string LetterList(const std::string &what, char letter)
		{
			std::vector<Entry> entries;
			if (what == "npcs") {
				for (int npc = 0; npc < static_cast<int>(Npcs().size()); ++npc)
					if (Letter(Npcs()[npc].name) == letter)
						entries.push_back({Npcs()[npc].name, NpcAndZone(npc)});
			}
			else
				for (const Item &item : Items()) {
					const bool in = what == "rewards" ? Quests().finals.count(item.id) > 0 : item.kind == Item::Wanted;
					if (in && Letter(item.name) == letter)
						entries.push_back({item.name, Link((what == "rewards" && HasSteps(item.id) ? "steps " : "item ") + std::to_string(item.id), item.name)});
				}
			const char *title = what == "npcs" ? "People: " : what == "rewards" ? "Quests, by their last reward: " : "Items somebody wants: ";
			return Title(title + std::string(1, letter)) + Letters(what) + Br + Br +
			       (entries.empty() ? std::string("None.") : Sorted(std::move(entries)));
		}

		std::string Found(const std::string &text)
		{
			const std::string wanted = Lower(text);
			auto has = [&](const std::string &name) { return Lower(name).find(wanted) != std::string::npos; };
			std::vector<Entry> items, npcs, zones;
			for (const Item &item : Items())
				if (item.kind != Item::Other && has(item.name))
					items.push_back({item.name, Link("item " + std::to_string(item.id), item.name)});
			for (int npc = 0; npc < static_cast<int>(Npcs().size()); ++npc)
				if (has(Npcs()[npc].name))
					npcs.push_back({Npcs()[npc].name, NpcAndZone(npc)});
			for (int zone = 0; zone < static_cast<int>(Zones().size()); ++zone)
				if (has(Zones()[zone].name))
					zones.push_back({Zones()[zone].name, ZoneRef(zone)});
			std::string page = Title("Found: " + text);
			for (auto &[title, list] : {std::pair<const char *, std::vector<Entry> &>{"Zones", zones}, {"People", npcs}, {"Items", items}}) {
				if (list.empty())
					continue;
				const size_t more = list.size() > MaxFound ? list.size() - MaxFound : 0;
				list.resize(list.size() - more);
				page += Section(title) + Sorted(list) + (more ? "and " + std::to_string(more) + " more" + Br : "");
			}
			return zones.empty() && npcs.empty() && items.empty() ? page + Br + "Nothing with that in its name." : page;
		}

		std::string Carried()
		{
			const Index &index = Quests();
			std::string page = Title("What you carry for a quest");
			std::vector<Entry> entries;
			std::set<int> steps;
			for (const auto &[id, count] : m_player.carried) {
				const Item *item = FindItem(id);
				if (!item || (item->kind != Item::Wanted && item->kind != Item::Part))
					continue;
				entries.push_back({item->name, (count > 1 ? std::to_string(count) + " x " : "") + ItemRef(id)});
				for (int at : index.In(index.wanted_by, id))
					steps.insert(at);
			}
			if (entries.empty())
				return page + Br + "Nothing you carry is wanted by anybody.";
			std::string ready, begun;
			size_t readies = 0, beguns = 0;
			for (int at : steps) {
				const Wants &wants = index.steps[at].wants;
				size_t have = 0;
				for (const Slot &slot : wants.slots)
					have += Has(m_player.carried, slot) >= slot.count;
				const std::string outcome = Outcome(at);
				if (outcome.empty())
					continue;
				const std::string line = NpcAndZone(Steps()[at].npc) + Br + Indent + Asked(at, true) + " " + Colored(Faint, "for") + " " + outcome + Br;
				if (have == wants.slots.size() && readies++ < MaxHandIns)
					ready += line;
				else if (have < wants.slots.size() && beguns++ < MaxHandIns)
					begun += line;
			}
			auto part = [](const char *title, const std::string &lines, size_t n) {
				return lines.empty() ? "" : Section(title) + lines + (n > MaxHandIns ? "and " + std::to_string(n - MaxHandIns) + " more" + Br : "");
			};
			page += part("You have all of it", ready, readies) + part("You have some of it", begun, beguns);
			return page + Section("The items") + Sorted(std::move(entries));
		}

		// --- Quests: one step's reward handed in at the next.

		// The steps that give an item, but those that only give it back.
		std::vector<int> Givers(int item) const
		{
			std::vector<int> out;
			for (int at : Quests().In(Quests().given_by, item))
				if (!Quests().Returned(at, item))
					out.push_back(at);
			return out;
		}
		bool HasSteps(int item) const
		{
			for (int at : Givers(item))
				if (!Quests().steps[at].wants.slots.empty())
					return true;
			for (int at : Quests().In(Quests().made_by, item))
				if (Recipes()[at].skill[0] == '\0' || Quests().finals.count(item))
					return true;
			return false;
		}
		struct Chain
		{
			std::set<int> items, steps, recipes;
			std::set<int> had; // by a step or a recipe in it
			std::vector<std::pair<bool, int>> order; // a recipe or a step, each after what it needs
			std::map<int, std::vector<int>> others;  // a step: those of other NPCs who give the same for the asking
			bool cut = false;
		};
		void Gather(int item, bool last, Chain &chain) const
		{
			// One that's dropped or sold isn't had by a quest, whoever gives it too. Its page says all that.
			const Item *known = FindItem(item);
			if (!chain.items.insert(item).second || !known || (!last && Around(*known)))
				return;
			auto needs = [&](const Wants &wants) {
				for (const Slot &slot : wants.slots)
					for (int id : slot.items)
						Gather(id, false, chain);
			};
			auto add = [&](bool recipe, int at) {
				if (chain.order.size() < MaxSteps)
					chain.order.push_back({recipe, at});
				else
					chain.cut = true;
			};
			// Of those who only have to be asked, one: whoever's in it already, or else the first.
			std::vector<int> givers, asked;
			for (int at : Givers(item)) {
				const Wants &wants = Quests().steps[at].wants;
				(wants.slots.empty() && wants.copper == 0 ? asked : givers).push_back(at);
			}
			if (!asked.empty()) {
				auto met = [&](int at) {
					return std::any_of(chain.steps.begin(), chain.steps.end(), [&](int step) { return Steps()[step].npc == Steps()[at].npc; });
				};
				auto first = std::find_if(asked.begin(), asked.end(), met);
				const int one = first != asked.end() ? *first : asked[0];
				givers.push_back(one);
				for (int at : asked)
					if (Steps()[at].npc != Steps()[one].npc)
						chain.others[one].push_back(at);
			}
			for (int at : givers)
				if (chain.steps.insert(at).second) {
					needs(Quests().steps[at].wants);
					add(false, at);
					chain.had.insert(Quests().steps[at].gives.begin(), Quests().steps[at].gives.end());
				}
			for (int at : Quests().In(Quests().made_by, item))
				if (chain.recipes.insert(at).second) {
					needs(Quests().recipes[at].wants);
					for (int within : ReadIds(Recipes()[at].in))
						Gather(within, false, chain);
					add(true, at);
					chain.had.insert(Quests().recipes[at].gives.begin(), Quests().recipes[at].gives.end());
				}
		}

		// Where the likeliest comes from, for one that isn't had by a step.
		std::string FromText(int id) const
		{
			const Item *item = FindItem(id);
			const std::vector<std::string> lines = item ? Split(item->from, '\n') : std::vector<std::string>();
			if (lines.empty())
				return "";
			auto best = std::find_if(lines.begin(), lines.end(), [](const std::string &line) { return line[0] == 'M'; });
			const std::string &line = best != lines.end() ? *best : lines[0];
			const char *how = line[0] == 'M' ? "sold by " : line[0] == 'D' || line[0] == 'B' ? "dropped by " : "";
			return how + Text(line.substr(1)) + (lines.size() > 1 ? Colored(Faint, " and others") : "");
		}

		std::string StepsPage(int id)
		{
			Chain chain;
			Gather(id, true, chain);
			std::string page = Title(ItemName(id)) + ItemRef(id) + Colored(Faint, ": every step to it, each after what it needs") + Br;
			if (const std::string look = LookLink(id); !look.empty())
				page += look + Br;
			int n = 0;
			std::set<std::string> told;
			for (const auto &[recipe, at] : chain.order) {
				const Index::StepItems &items = recipe ? Quests().recipes[at] : Quests().steps[at];
				std::string lines;
				if (recipe)
					lines += "Make " + ItemRef(items.gives[0]) + ": " + RecipeText(at) + Br;
				else {
					const std::string conditions = ConditionsText(Steps()[at]), asked = Asked(at, true);
					lines += NpcAndZone(Steps()[at].npc) + (conditions.empty() ? "" : " " + Colored(Condition, "(" + conditions + ")")) + Br;
					if (!asked.empty())
						lines += Indent + asked + Br;
					lines += Indent + Colored(Reward, "Gives ") + GivesText(items.gives) + Br;
					if (auto others = chain.others.find(at); others != chain.others.end()) {
						std::string who;
						std::set<int> npcs;
						for (int other : others->second)
							if (npcs.insert(Steps()[other].npc).second && npcs.size() <= 8)
								who += (who.empty() ? "" : "; ") + NpcAndZone(Steps()[other].npc);
						lines += Indent + Colored(Faint, "Or from: ") + who + (npcs.size() > 8 ? "; and " + std::to_string(npcs.size() - 8) + " more" : "") + Br;
					}
				}
				for (const Slot &slot : items.wants.slots)
					for (int item : slot.items)
						if (const std::string from = FromText(item); !from.empty())
							lines += Indent + ItemRef(item) + ": " + from + Br;
						else if (!chain.had.count(item))
							lines += Indent + ItemRef(item) + ": " + Colored(Faint, Unknown) + Br;
				if (told.insert(lines).second) // one that only differs in its talk isn't another step
					page += Br + (std::to_string(++n) + ". ") + lines;
			}
			if (chain.cut)
				page += Br + std::string("There's more to it than fits here.");
			return page;
		}

		// The last rewards a wanted item is on the way to.
		std::vector<int> LeadsTo(int id) const
		{
			const Index &index = Quests();
			std::set<int> seen = {id};
			std::vector<int> queue = {id}, out;
			for (size_t i = 0; i < queue.size() && queue.size() < 500; ++i) {
				auto reach = [&](const std::vector<int> &gives) {
					for (int item : gives)
						if (seen.insert(item).second)
							queue.push_back(item);
				};
				if (i > 0 && index.finals.count(queue[i]))
					out.push_back(queue[i]);
				if (i > 0) // one that's to be had without a quest isn't on the way
					if (const Item *item = FindItem(queue[i]); item && Around(*item))
						continue;
				for (int at : index.In(index.wanted_by, queue[i]))
					if (!index.Returned(at, queue[i]) || index.steps[at].gives.size() > 1)
						reach(index.steps[at].gives);
				for (int at : index.In(index.taken_by, queue[i]))
					reach(index.recipes[at].gives);
			}
			return out;
		}

		const Player &m_player;
		bool m_hide;
		bool m_hidden = false; // something was
	};

	std::string Xml()
	{
		using SidlXml::Box, SidlXml::Button, SidlXml::Checkbox, SidlXml::Fill, SidlXml::Head;
		std::string x = "<?xml version=\"1.0\"?>\n<XML ID=\"EQInterfaceDefinitionLanguage\">\n";
		x += Button("QJW_Back", "Back", "The page before", {2, 2, 50, 20, true});
		x += Button("QJW_Home", "Contents", "The journal's first page", {54, 2, 66, 20, true});
		x += Box("QJW_Text", {126, 1, 140, 22, true});
		x += Button("QJW_Find", "Find", "Items, people and zones with that in their names", {268, 2, 50, 20, true});
		x += Checkbox("QJW_Hide", "Hide spoilers", "Phrases and rewards are only told when you ask for them", {326, 2, 130, 20, true});
		x += Head("STMLbox", "QJW_Page") + "<Font>3</Font><DrawTemplate>WDT_Inner</DrawTemplate>" + Fill(2, 26) +
			"<Style_Border>true</Style_Border><Style_VScroll>true</Style_VScroll></STMLbox>\n";
		x += std::string("<Screen item=\"") + QuestJournal::Screen + "\"><RelativePosition>false</RelativePosition><Location><X>140</X><Y>70</Y></Location>"
			"<Size><CX>480</CX><CY>400</CY></Size><Text>Quest Journal</Text><Style_Transparent>false</Style_Transparent>"
			"<DrawTemplate>WDT_Rounded</DrawTemplate><Style_Titlebar>true</Style_Titlebar><Style_Closebox>true</Style_Closebox>"
			"<Style_Minimizebox>true</Style_Minimizebox><Style_Border>true</Style_Border><Style_Sizable>true</Style_Sizable>"
			"<Pieces>QJW_Back</Pieces><Pieces>QJW_Home</Pieces><Pieces>QJW_Text</Pieces><Pieces>QJW_Find</Pieces><Pieces>QJW_Hide</Pieces>"
			"<Pieces>QJW_Page</Pieces></Screen>\n</XML>\n";
		return x;
	}
}

QuestPages::Label QuestPages::ItemLabel(int id)
{
	const Item *item = FindItem(id);
	if (!item || item->kind == Item::Other)
		return Label::None;
	return item->kind == Item::Given ? Label::Reward : Label::QuestItem;
}

std::string QuestPages::ItemLink(int id)
{
	const Label label = ItemLabel(id);
	return label == Label::None ? "" : Link("item " + std::to_string(id), label == Label::QuestItem ? "QUEST ITEM" : "Quest reward");
}

std::string QuestPages::Page(const std::string &address, const Player &player, bool hide)
{
	return Maker(player, hide).Make(address);
}

std::string QuestPages::Address(const std::string &notify)
{
	const std::string mark = "0,quest ";
	return notify.rfind(mark, 0) == 0 ? notify.substr(mark.size()) : "";
}

void QuestJournal::AddDefinitions(SidlDefinitions &defs)
{
	if (defs.WindowTemplate("WDT_Rounded") && !defs.Piece(Screen))
		defs.LoadText(Xml(), Screen);
}

void QuestJournal::Attach(WindowManager &windows, bool hide, Host host)
{
	m_windows = &windows;
	m_host = std::move(host);
	m_visits.clear();
	if (SidlWindow *wnd = windows.Find(Screen))
		if (SidlWindow::Control *box = wnd->Find("QJW_Text"))
			box->max_chars = 40;
	SetHide(hide);
}

void QuestJournal::SetHide(bool hide)
{
	m_hide = hide;
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (SidlWindow::Control *box = wnd ? wnd->Find("QJW_Hide") : nullptr) {
		box->checked = hide;
		box->decal = hide ? "A_CheckBoxPressed" : "A_CheckBoxNormal";
	}
}

void QuestJournal::Toggle()
{
	if (!m_windows || !m_windows->Find(Screen))
		return;
	if (m_windows->Shown(Screen)) {
		m_windows->Show(Screen, false);
		return;
	}
	if (m_visits.empty())
		m_visits.push_back({"home"});
	m_windows->Show(Screen, true);
	m_windows->Raise(Screen);
	Show(true);
}

void QuestJournal::Open(const std::string &address)
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd)
		return;
	if (!m_visits.empty())
		if (const SidlWindow::Control *page = wnd->Find("QJW_Page"))
			m_visits.back().scroll = page->scroll_pos;
	if (m_visits.empty() || m_visits.back().address != address)
		m_visits.push_back({address});
	if (m_visits.size() > 100)
		m_visits.erase(m_visits.begin());
	m_windows->Show(Screen, true);
	m_windows->Raise(Screen);
	Show(false);
}

void QuestJournal::Show(bool keep_scroll)
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	SidlWindow::Control *page = wnd ? wnd->Find("QJW_Page") : nullptr;
	if (!page || m_visits.empty())
		return;
	m_player = m_host.player();
	std::string text = QuestPages::Page(m_visits.back().address, m_player, m_hide && !m_visits.back().revealed);
	if (text.empty())
		text = "There's no such page.";
	if (keep_scroll)
		page->text = text;
	else
		page->SetStml(text);
	if (SidlWindow::Control *back = wnd->Find("QJW_Back"))
		back->enabled = m_visits.size() > 1;
}

void QuestJournal::Find()
{
	SidlWindow *wnd = m_windows->Find(Screen);
	const SidlWindow::Control *box = wnd ? wnd->Find("QJW_Text") : nullptr;
	std::string text = box ? box->text : "";
	text.erase(0, text.find_first_not_of(' '));
	text.erase(text.find_last_not_of(' ') + 1);
	if (!text.empty())
		Open("find " + text);
}

bool QuestJournal::Click(const std::string &window, const std::string &control)
{
	SidlWindow *wnd = m_windows && (window == Screen || window == "ItemDisplayWindow") ? m_windows->Find(window) : nullptr;
	if (!wnd || !m_windows->Find(Screen))
		return false;
	if (SidlWindow::Control *box = wnd->Find(control); box && box->link_clicked.action == Stml::Link::Action::Notify) {
		const std::string address = QuestPages::Address(box->link_clicked.value);
		if (address.empty())
			return false;
		box->link_clicked = {};
		if (address == "reveal" && !m_visits.empty()) {
			m_visits.back().revealed = true;
			Show(true);
		}
		else if (address.rfind("look ", 0) == 0) {
			const int item = std::atoi(address.c_str() + 5);
			if (m_host.look)
				m_host.look(item, ItemName(item));
		}
		else
			Open(address);
		return true;
	}
	if (window != Screen)
		return false;
	if (control == "QJW_Back" && m_visits.size() > 1) {
		m_visits.pop_back();
		Show(false);
		if (SidlWindow::Control *page = wnd->Find("QJW_Page"))
			page->scroll_pos = m_visits.back().scroll;
	}
	else if (control == "QJW_Home")
		Open("home");
	else if (control == "QJW_Find")
		Find();
	else if (control == "QJW_Hide") {
		SetHide(!m_hide);
		if (m_host.save_hide)
			m_host.save_hide(m_hide);
		for (Visit &visit : m_visits)
			visit.revealed = false;
		Show(false); // from the top, where it says so
	}
	return true;
}

bool QuestJournal::Enter()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd || !m_windows->Shown(Screen) || !wnd->Focused("QJW_Text"))
		return false;
	Find();
	return true;
}

void QuestJournal::Frame(uint64_t now_ms)
{
	// What the player carries is on the page: made again when that's changed.
	if (!m_windows || now_ms - m_checked_ms < 500)
		return;
	m_checked_ms = now_ms;
	if (!m_windows->Shown(Screen))
		return;
	if (m_visits.empty()) { // up already as the game starts, as the layout had it
		m_visits.push_back({"home"});
		Show(false);
		return;
	}
	const QuestPages::Player now = m_host.player();
	auto as_shown = [](const QuestPages::Player &p) { return std::tie(p.name, p.zone, p.class_id, p.race, p.level, p.carried, p.banked); };
	if (as_shown(now) != as_shown(m_player))
		Show(true);
}
