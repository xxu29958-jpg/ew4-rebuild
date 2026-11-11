#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/new_game.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
using namespace ew4;
namespace fs = std::filesystem;
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
std::string text(const fs::path &p) {
    std::ifstream in(p);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
struct Fixture {
    content::CombatCatalog combat;
    runtime::AcademyCatalog academy;
    std::string pack, profile;
    explicit Fixture(const fs::path &assets) {
        std::ifstream c(assets / "combat-catalog.txt"), a(assets / "academy.txt");
        combat = content::read_combat_catalog(c);
        academy = runtime::read_academy_catalog(a, text(assets / "academy-content-id.txt"));
        pack = text(assets / "content-id.txt");
        profile = text(assets / "profile-content-id.txt");
    }
    runtime::CareerState fresh(int seed, bool owned) {
        auto c = runtime::new_career(pack, profile);
        c.inventory.content_id = "reference-items";
        c.inventory.idle_random = rules::PlatformRandom(seed).state();
        c.idle_headquarters.medals = 10000;
        c.badges = 100;
        if (owned) {
            c.idle_headquarters.commander_roster.push_back(195);
            c.idle_headquarters.reserve_commanders.emplace(
                195, rules::make_headquarters_commander(combat.definitions, 195));
        }
        runtime::initialize_academy(c, academy);
        return c;
    }
    runtime::CareerState load(const fs::path &file) {
        return persistence::decode_career_save(tools::read_file(file), pack, profile, combat.definitions).state;
    }
    void write(const fs::path &dir, const runtime::CareerState &c) {
        check(!fs::exists(dir), "Output already exists");
        fs::create_directories(dir);
        persistence::save_career(dir, c, combat.definitions, 0);
        auto loaded = persistence::load_career(dir, pack, profile, combat.definitions);
        check(loaded.saved && loaded.saved->format_version == persistence::current_career_format && loaded.saved->state == c,
              "Current-format full roundtrip differs");
    }
};
void reference_test(Fixture &f, const fs::path &file) {
    std::ifstream in(file);
    std::string tag;
    int version;
    check(bool(in >> tag >> version) && tag == "EW4-ACADEMY-REFERENCE" && version == 1, "Reference header");
    auto read = [&] {
        int value;
        check(bool(in >> value), "Truncated original row");
        return value;
    };
    for (int sample = 0; sample < 3; ++sample) {
        check(bool(in >> tag) && tag == "ROLL", "Roll header");
        const int seed = read(), owned = read();
        auto c = f.fresh(seed, owned != 0);
        for (int step = 0; step < 3; ++step) {
            if (step)
                check(runtime::refresh_academy(c, f.academy, step == 1 ? 0 : 2), "Refresh rejected");
            check(bool(in >> tag) && tag == (step ? "REFRESH" : "INITIAL"), "Offer header");
            for (const auto &group : c.academy->groups)
                for (const auto &offer : group) {
                    const int id = read(), medals = read(), badges = read();
                    check(offer == runtime::AcademyOffer{id, medals, badges}, "Original candidate/price differs");
                }
            check(bool(in >> tag) && tag == "NEXT", "Random header");
            rules::PlatformRandom random;
            random.restore(c.inventory.idle_random);
            check(random.next() == read(), "Original random stream differs");
            c.inventory.idle_random = random.state();
        }
        check(bool(in >> tag) && tag == "POINTS" && c.idle_headquarters.refresh_progress == read(),
              "Refresh debit differs");
    }
    for (int sample = 0; sample < 6; ++sample) {
        check(bool(in >> tag) && tag == "BUY", "Purchase header");
        std::array<int, 14> r{};
        for (auto &v : r)
            v = read();
        auto c = f.fresh(17, false);
        const auto currency = static_cast<runtime::AcademyCurrency>(r[2]);
        auto &hq = c.idle_headquarters;
        hq.medals = r[2] ? 10000 : r[4];
        c.badges = r[2] ? r[4] : 100;
        const auto before = c;
        check(runtime::academy_purchase_available(c, f.academy, r[0], r[1], r[5], currency) == bool(r[6]),
              "Original availability differs");
        bool ok = runtime::buy_academy_commander(c, f.combat.definitions, f.academy, r[0], r[1], r[5], currency);
        check((ok ? r[5] : -1) == r[7] && hq.medals == r[8] && c.badges == r[9] &&
                  c.academy->groups[r[0]][r[1]].commander == r[10] && int(hq.commander_roster.size()) == r[11],
              "Original purchase state differs");
        if (ok) {
            const auto &commander = hq.reserve_commanders.at(r[5]);
            check(commander.rank == r[12] && commander.nobility_rank == r[13], "Original recruited levels differ");
        } else
            check(c == before, "Rejected transaction mutated profile");
    }
    // Refresh producers were qualified in attack_action; consume the original
    // clamp observations here without claiming a new implementation comparison.
    for (int i = 0; i < 5; ++i) {
        check(bool(in >> tag) && tag == "GAIN", "Gain header");
        for (int j = 0; j < 6; ++j)
            (void)read();
    }
    check(bool(in >> tag) && tag == "END" && !(in >> tag), "Reference trailing data");
    std::cout << "Original 9 offer states, 9 RNG successors, 6 currency transactions match\n";
}
void qualify(Fixture &f, const fs::path &save, const fs::path &out) {
    const auto old = f.load(save);
    auto migrated = old;
    check(!old.academy && runtime::initialize_academy(migrated, f.academy), "Expected pre-academy sample");
    auto normalized = migrated;
    normalized.academy.reset();
    if (old.battle)
        normalized.battle->platform_random = old.battle->platform_random;
    else
        normalized.inventory.idle_random = old.inventory.idle_random;
    check(normalized == old, "Migration changed preexisting state outside consumed RNG");
    const auto same = migrated;
    check(!runtime::initialize_academy(migrated, f.academy) && migrated == same, "Reopen rerolled offers");
    f.write(out / "migrated-main", migrated);
    auto c = old;
    auto &hq = runtime::headquarters(c);
    hq.medals = 10000;
    hq.refresh_progress = 300;
    c.badges = 20;
    check(bool(c.battle), "Expected active battle fixture");
    c.battle->platform_random = rules::PlatformRandom(17);
    runtime::initialize_academy(c, f.academy);
    f.write(out / "fixture", c);
    const auto fixture = c;
    const int medal_id = c.academy->groups[0][0].commander;
    for (int invalid : {-1, 9999}) {
        check(!runtime::buy_academy_commander(c, f.combat.definitions, f.academy, 0, 0, invalid,
                                              runtime::AcademyCurrency::medals) &&
                  c == fixture,
              "Stale selection accepted");
    }
    c.unlocked_commander_slots = int(hq.commander_roster.size());
    auto full = c;
    check(!runtime::buy_academy_commander(c, f.combat.definitions, f.academy, 0, 0, medal_id,
                                          runtime::AcademyCurrency::medals) &&
              c == full,
          "Full roster charged");
    c = fixture;
    check(runtime::buy_academy_commander(c, f.combat.definitions, f.academy, 0, 0, medal_id,
                                         runtime::AcademyCurrency::medals),
          "Medal purchase rejected");
    f.write(out / "after-medals", c);
    auto purchased = c;
    check(!runtime::buy_academy_commander(c, f.combat.definitions, f.academy, 0, 0, medal_id,
                                          runtime::AcademyCurrency::medals) &&
              c == purchased,
          "Double purchase charged");
    const int badge_id = c.academy->groups[2][0].commander;
    check(runtime::buy_academy_commander(c, f.combat.definitions, f.academy, 2, 0, badge_id,
                                         runtime::AcademyCurrency::badges),
          "Badge purchase rejected");
    f.write(out / "after-badges", c);
    check(runtime::refresh_academy(c, f.academy, 0), "First refresh rejected");
    f.write(out / "after-refresh0", c);
    check(runtime::refresh_academy(c, f.academy, 2), "Second refresh rejected");
    f.write(out / "after-refresh2", c);
    const auto exhausted = c;
    check(!runtime::refresh_academy(c, f.academy, 0) && c == exhausted, "Empty refresh altered RNG or offers");
    // A small exhausted pool must retain old candidates in the exclusion set,
    // leave empty offers and consume no random numbers.
    auto small = f.academy;
    small.commanders.clear();
    small.commanders.emplace(medal_id, f.academy.commanders.at(medal_id));
    auto empty = f.fresh(17, false);
    empty.academy->groups = {};
    empty.academy->groups[0][0] = {medal_id, 1, 0};
    const auto rng = empty.inventory.idle_random;
    check(runtime::refresh_academy(empty, small, 0) &&
              empty.academy->groups[0] == std::array<runtime::AcademyOffer, 6>{} &&
              empty.inventory.idle_random == rng,
          "Exhausted pool behavior differs");
    auto fresh = runtime::new_career(f.pack, f.profile);
    check(fresh.idle_headquarters.refresh_progress == 300, "Original initial refresh allowance missing");
    std::cout << "Migration preserved previous fields; format5/guards/refresh passed. QA candidates " << medal_id
              << ' ' << badge_id << '\n';
}
int main(int argc, char **argv) {
    try {
        check(argc >= 4, "academy-test --reference assets reference | --qualify assets save output | --compare "
                         "assets expected actual");
        Fixture f(argv[2]);
        if (std::string(argv[1]) == "--reference")
            reference_test(f, argv[3]);
        else if (std::string(argv[1]) == "--qualify" && argc == 5)
            qualify(f, argv[3], argv[4]);
        else if (std::string(argv[1]) == "--compare" && argc == 5) {
            check(f.load(argv[3]) == f.load(argv[4]), "Complete career differs");
            std::cout << "Complete career states match\n";
        } else
            throw std::runtime_error("Unknown academy test mode");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
