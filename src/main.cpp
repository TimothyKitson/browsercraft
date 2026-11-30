#include "World/BiomeColours.h"
#include "Core/Application.h"
#include "Core/Packs.h"
#include "World/WorldGen.h"
#include "World/TrialChamber.h"
#include "Game/VillageLoot.h"
#include "Game/Discs.h"
#include "Renderer/Atlas.h"
#include "Game/Crafting.h"
#include <sstream>
#include "Game/RecipeBook.h"
#include "Game/Tools.h"
#include "Game/Stonecutting.h"
#include "Game/Smithing.h"
#include "Game/Smelting.h"
#include "Game/StructureLoot.h"
#include "Game/EntityLoot.h"
#include "Game/Trial.h"
#include "Game/Farming.h"
#include "Entity/MobType.h"
#include <chrono>
#include <ctime>
#include "World/ChunkMesher.h"
#include <set>
#include <algorithm>
#include "World/Structures.h"
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <stdexcept>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

namespace
{
    // Dev tool: sample the height field over a wide area and report what
    // the generator is actually producing. Far more useful for tuning
    // terrain than squinting at screenshots, and needs no window.
    // Measures how clumpy the sea floor is. White noise gives runs of
    // about 1.5 blocks -- the salt-and-pepper look; real patches run ten
    // or more. Cheap way to prove the change did what it claims.
    // Dev tool: how much of each ore there actually is, and at what
    // depth. Guessing at ore rates is how a world ends up either paved
    // with diamond or with none in it, and the numbers here are
    // comparable with Minecraft's own published ones.
    int printVillageInfo(uint32_t seed)
    {
        const WorldGen generator(seed);

        int spawnX = 0, spawnY = 0, spawnZ = 0;
        generator.findSpawn(spawnX, spawnY, spawnZ);

        const WorldGen::VillageTally tally = generator.surveyVillages(spawnX, spawnZ, 4);

        std::printf("Villages near spawn (%d, %d), nine squares a side:\n", spawnX, spawnZ);
        std::printf("  sites drawn   %d\n", tally.sites);
        std::printf("  wrong biome   %d\n", tally.wrongBiome);
        std::printf("  in the sea    %d\n", tally.tooWet);
        std::printf("  too steep     %d\n", tally.tooSteep);
        std::printf("  built         %d\n", tally.built);

        const Village::Site nearest = generator.nearestVillage(spawnX, spawnZ, 4);
        if (nearest.exists)
        {
            const int dx = nearest.x - spawnX;
            const int dz = nearest.z - spawnZ;
            std::printf("  nearest       %d, %d (%d blocks away)\n", nearest.x, nearest.z,
                        static_cast<int>(std::sqrt(static_cast<double>(dx) * dx +
                                                   static_cast<double>(dz) * dz)));
        }
        else
        {
            std::printf("  nearest       none\n");
            return 0;
        }

        // Build the nearest village for real and walk it, so this says
        // what the generator put down rather than what the plan asked
        // for. Chunks are generated here outright rather than waiting
        // on a running game to stream them in.
        std::printf("\nThe village at %d, %d (%s):\n", nearest.x, nearest.z,
                    biomeName(generator.biomeAt(nearest.x, nearest.z)));

        const int fromChunkX = (nearest.x - Village::MAX_RADIUS - 1) / Chunk::SX - 1;
        const int toChunkX = (nearest.x + Village::MAX_RADIUS + 1) / Chunk::SX + 1;
        const int fromChunkZ = (nearest.z - Village::MAX_RADIUS - 1) / Chunk::SZ - 1;
        const int toChunkZ = (nearest.z + Village::MAX_RADIUS + 1) / Chunk::SZ + 1;

        std::map<std::pair<int, int>, BlockId> chests;
        for (int cz = fromChunkZ; cz <= toChunkZ; ++cz)
            for (int cx = fromChunkX; cx <= toChunkX; ++cx)
            {
                Chunk chunk(ChunkPos{ cx, cz });
                generator.generate(chunk);

                for (int lx = 0; lx < Chunk::SX; ++lx)
                    for (int lz = 0; lz < Chunk::SZ; ++lz)
                        for (int y = Chunk::MIN_Y; y < Chunk::MAX_Y; ++y)
                            if (chunk.getBlock(lx, y, lz) == Blocks::Chest)
                                chests[{ cx * Chunk::SX + lx, cz * Chunk::SZ + lz }] =
                                    static_cast<BlockId>(y);
            }

        for (const Village::Building& building : Village::plan(nearest, seed))
        {
            if (!Village::isHouse(building.kind)) continue;

            bool said = false;
            for (const auto& entry : chests)
            {
                const int x = entry.first.first;
                const int z = entry.first.second;
                if (x < building.x || x >= building.x + building.width) continue;
                if (z < building.z || z >= building.z + building.depth) continue;

                const int y = static_cast<int>(entry.second);
                std::printf("  %-11s chest at %d,%d,%d:", Village::name(building.kind), x, y, z);
                for (const VillageLoot::Stack& stack :
                     VillageLoot::rollFor(building.kind, x, y, z, seed))
                    std::printf(" %dx%s", stack.count, displayName(stack.id));
                std::printf("\n");
                said = true;
                break;
            }

            if (!said)
                std::printf("  %-11s at %d,%d has NO CHEST\n", Village::name(building.kind),
                            building.x, building.z);
        }

        return 0;
    }

    int printOreInfo(uint32_t seed)
    {
        const WorldGen generator(seed);

        constexpr int BANDS = 8;
        constexpr int BAND_HEIGHT = 16;

        // One row per ore, one column per sixteen-block band from
        // bedrock up.
        struct Ore { const char* name; BlockId id; };
        const Ore ORES[] = {
            { "coal",    Blocks::CoalOre },
            { "iron",    Blocks::IronOre },
            { "gold",    Blocks::GoldOre },
            { "diamond", Blocks::DiamondOre },
            { "emerald", Blocks::EmeraldOre },
            { "redstone", Blocks::RedstoneOre },
            { "copper",   Blocks::CopperOre },
            // Not ores, but counted the same way and for the same
            // reason: these are what the rock is made of, and the only
            // way to tell whether there is enough of them to see is to
            // count them.
            { "granite",   Blocks::Granite },
            { "diorite",   Blocks::Diorite },
            { "andesite",  Blocks::Andesite },
            { "deepslate", Blocks::Deepslate },
            { "tuff",      Blocks::Tuff },
            { "calcite",   Blocks::Calcite },
        };
        constexpr int ORE_COUNT = static_cast<int>(sizeof(ORES) / sizeof(ORES[0]));

        long long found[ORE_COUNT][BANDS] = {};
        long long stoneIn[BANDS] = {};
        long long total[ORE_COUNT] = {};
        long long stone = 0;

        constexpr int SPAN = 6;   // chunks either way
        for (int cz = -SPAN; cz <= SPAN; ++cz)
            for (int cx = -SPAN; cx <= SPAN; ++cx)
            {
                Chunk chunk(ChunkPos{ cx, cz });
                generator.generate(chunk);

                for (int y = 0; y < BANDS * BAND_HEIGHT && y < Chunk::MAX_Y; ++y)
                {
                    const int band = y / BAND_HEIGHT;
                    for (int lz = 0; lz < Chunk::SZ; ++lz)
                        for (int lx = 0; lx < Chunk::SX; ++lx)
                        {
                            const BlockId id = chunk.getBlock(lx, y, lz);
                            if (isStoneFamily(id)) { ++stoneIn[band]; ++stone; }
                            if (id == Blocks::Stone) continue;

                            for (int o = 0; o < ORE_COUNT; ++o)
                                if (id == ORES[o].id)
                                {
                                    ++found[o][band];
                                    ++total[o];
                                    if (!isStoneFamily(id)) { ++stoneIn[band]; ++stone; }
                                }
                        }
                }
            }

        std::printf("seed %u, %d x %d chunks\n", seed, SPAN * 2 + 1, SPAN * 2 + 1);
        std::printf("stone and ore sampled: %lld blocks\n\n", stone);

        std::printf("%-9s %8s  per 1000 stone, by height\n", "", "total");
        std::printf("%-9s %8s ", "", "");
        for (int b = 0; b < BANDS; ++b) std::printf("%5d", b * BAND_HEIGHT);
        std::printf("\n");

        for (int o = 0; o < ORE_COUNT; ++o)
        {
            std::printf("%-9s %8lld ", ORES[o].name, total[o]);
            for (int b = 0; b < BANDS; ++b)
            {
                const double rate = stoneIn[b] > 0
                    ? 1000.0 * static_cast<double>(found[o][b]) / static_cast<double>(stoneIn[b])
                    : 0.0;
                std::printf("%5.1f", rate);
            }
            std::printf("\n");
        }

        std::printf("\nMinecraft, for comparison: coal is far and away the commonest,\n");
        std::printf("iron next, then gold deep down, and diamond rarest of all and\n");
        std::printf("only below about y=16.\n");
        return 0;
    }


    // Which tiles the resource pack does not cover.
    //
    // A pack name with a typo in it is otherwise invisible: the tile
    // quietly comes out painted, and the only way to notice is to
    // recognise a hand-drawn block in a screenshot full of real ones.
    int printPackCheck()
    {
        const std::vector<PackGap> gaps = packGaps();
        const int total = packTileCount();

        std::printf("%d tiles want a texture from the pack.\n", total);

        const std::vector<int> unlinked = unlinkedTiles();
        if (!unlinked.empty())
        {
            std::printf("\n%zu painted tiles have no pack file linked at all:\n ", unlinked.size());
            for (int tile : unlinked) std::printf(" %d", tile);
            std::printf("\nLink them in Atlas.cpp, or list them as drawn on purpose.\n");
            return 1;
        }

        if (gaps.empty())
        {
            std::printf("Every one of them resolves to a file. Nothing falls back.\n");
            return 0;
        }

        std::printf("\n%zu fall back to a painted tile:\n", gaps.size());
        for (const PackGap& gap : gaps)
        {
            std::printf("  %-18s tried", gap.what.c_str());
            for (const std::string& name : gap.tried) std::printf(" %s.png", name.c_str());
            std::printf("\n");
        }
        std::printf("\nEither the pack does not have them or the name here is wrong.\n");
        return 1;
    }

    // Every structure in the game, where the nearest one is, and
    // whether it actually built. One place to look rather than a dev
    // screen each.
    int printStructureInfo(uint32_t seed)
    {
        const WorldGen over(seed);
        const WorldGen nether(seed, Dimension::Nether);
        const WorldGen end(seed, Dimension::End);

        std::printf("Structures for seed %u\n\n", seed);
        std::printf("  %-20s %-7s %14s  %s\n", "what", "grid", "nearest", "built");
        std::printf("  %-20s %-7s %14s  %s\n", "----", "----", "-------", "-----");

        int missing = 0;

        // Counts the blocks a structure is made of in the chunks round
        // a spot, which is the only honest way to say it was built:
        // the grid saying where one goes is not the same as one being
        // there.
        auto builtAt = [](const WorldGen& gen, int chunkX, int chunkZ, int reach,
                          bool (*belongs)(BlockId)) -> int
        {
            int found = 0;
            for (int cz = chunkZ - reach; cz <= chunkZ + reach; ++cz)
                for (int cx = chunkX - reach; cx <= chunkX + reach; ++cx)
                {
                    Chunk chunk(ChunkPos{ cx, cz });
                    gen.generate(chunk);
                    for (int y = Chunk::MIN_Y; y < Chunk::MAX_Y; ++y)
                        for (int lx = 0; lx < Chunk::SX; ++lx)
                            for (int lz = 0; lz < Chunk::SZ; ++lz)
                                if (belongs(chunk.getBlock(lx, y, lz))) ++found;
                }
            return found;
        };

        auto report = [&](const char* what, const Structures::Grid& grid,
                          const Structures::Spot& spot, int blocks)
        {
            char gridText[16];
            std::snprintf(gridText, sizeof(gridText), "%d/%d", grid.spacing, grid.separation);

            if (!spot.exists)
            {
                std::printf("  %-20s %-7s %14s  %s\n", what, gridText, "-", "NOT FOUND");
                ++missing;
                return;
            }

            char where[32];
            std::snprintf(where, sizeof(where), "%d, %d",
                          spot.chunkX * Structures::CHUNK, spot.chunkZ * Structures::CHUNK);
            std::printf("  %-20s %-7s %14s  %s (%d blocks)\n", what, gridText, where,
                        blocks > 8 ? "yes" : "NO BLOCKS", blocks);
            if (blocks <= 8) ++missing;
        };

        // The overworld's landmarks, each off its own grid.
        for (int k = 0; k < static_cast<int>(WorldGen::Landmark::Count); ++k)
        {
            const WorldGen::Landmark kind = static_cast<WorldGen::Landmark>(k);
            const int squares =
                kind == WorldGen::Landmark::WoodlandMansion ? 2 : 6;
            const Structures::Spot spot = over.nearestLandmark(kind, 0, 0, squares);

            int blocks = 0;
            if (spot.exists)
            {
                const int midX = spot.chunkX * Structures::CHUNK + 8;
                const int midZ = spot.chunkZ * Structures::CHUNK + 8;
                if (WorldGen::landmarkSuits(kind, over.kindAt(midX, midZ)))
                    blocks = builtAt(over, spot.chunkX, spot.chunkZ, 1,
                                     [](BlockId b) { return b == Blocks::Chest; });
            }
            report(WorldGen::landmarkName(kind), WorldGen::landmarkGrid(kind), spot, blocks * 9);
        }

        // The sea.
        {
            const Structures::Spot wreck = over.nearestShipwreck(0, 0, 14);
            report("Shipwreck", Structures::SHIPWRECK, wreck,
                   wreck.exists ? builtAt(over, wreck.chunkX, wreck.chunkZ, 1,
                                          [](BlockId b) { return b == Blocks::Planks; }) : 0);

            const Structures::Spot mon = over.nearestMonument(0, 0, 14);
            report("Ocean monument", Structures::OCEAN_MONUMENT, mon,
                   mon.exists ? builtAt(over, mon.chunkX, mon.chunkZ, 1,
                                        [](BlockId b) { return b == Blocks::Prismarine ||
                                                               b == Blocks::PrismarineBricks; }) : 0);
        }

        // The deep.
        {
            const Structures::Spot city = over.nearestAncientCity(0, 0, 6);
            report("Ancient city", Structures::ANCIENT_CITY, city,
                   city.exists ? builtAt(over, city.chunkX, city.chunkZ, 1, isDeepDark) : 0);
        }

        // The other two dimensions.
        {
            const Structures::Spot bast = nether.nearestBastion(0, 0, 6);
            report("Bastion", Structures::BASTION, bast,
                   bast.exists ? builtAt(nether, bast.chunkX, bast.chunkZ, 1, isBastionBlock) : 0);

            const Structures::Spot city = end.nearestEndCity(0, 0, 40);
            report("End city", Structures::END_CITY, city,
                   city.exists ? builtAt(end, city.chunkX, city.chunkZ, 1, isEndCityBlock) : 0);
        }

        // Strongholds are the exception: rings rather than a grid.
        {
            int sx = 0, sz = 0;
            Structures::nearestStronghold(0, 0, seed, sx, sz);
            std::printf("  %-20s %-7s %10d, %d  %s\n", "Stronghold", "rings", sx, sz,
                        "yes (always, by rings)");
        }

        std::printf("\n%s\n", missing == 0
                    ? "Every structure is where its grid says and built out of what it should be."
                    : "Some structures did not build -- see the lines above.");
        return missing == 0 ? 0 : 1;
    }


    // Every block in the game, and whether anybody can ever get one.
    //
    // A block that nothing generates and no recipe makes is content
    // that exists only in the block table. That is exactly what the
    // three swamp blocks were for a week: textured, painted, named,
    // and unreachable. Nothing caught it, because every other test
    // asks whether a block is correct rather than whether it is there.
    //
    // Walks to each structure by name rather than sweeping and hoping
    // to land on one. A blind sweep reported prismarine missing from a
    // world whose nearest monument was 160 chunks away.
    // Dev aid: every species and everything the game knows about it, in
    // one table. Written for reading rather than for parsing: the point
    // is to be able to run an eye down a column and see the one mob
    // that was given no drop, or no voice, or nowhere to live.
    int printMobInfo()
    {
        auto nameOf = [](StackId id) -> const char*
        {
            if (id == Blocks::Air) return "-";
            const char* named = displayName(id);
            return named && *named ? named : "?";
        };

        auto whereItLives = [](MobId id)
        {
            std::string where;
            auto note = [&where](const char* what)
            {
                if (!where.empty()) where += ",";
                where += what;
            };

            for (int k = 0; k < EntityManager::nightSpeciesCount(); ++k)
                if (EntityManager::nightSpecies(k) == id) { note("night"); break; }
            for (int k = 0; k < EntityManager::netherSpeciesCount(); ++k)
                if (EntityManager::netherSpecies(k) == id) { note("nether"); break; }
            for (int k = 0; k < EntityManager::endSpeciesCount(); ++k)
                if (EntityManager::endSpecies(k) == id) { note("end"); break; }
            for (int k = 0; k < EntityManager::caveSpeciesCount(); ++k)
                if (EntityManager::caveSpecies(k) == id) { note("cave"); break; }
            for (int k = 0; k < EntityManager::seaSpeciesCount(); ++k)
                if (EntityManager::seaSpecies(k) == id) { note("sea"); break; }

            for (int b = 0; b < Biomes::COUNT; ++b)
            {
                bool found = false;
                for (int roll = 0; roll < 200 && !found; ++roll)
                {
                    const float r = static_cast<float>(roll) / 200.0f;
                    if (EntityManager::pickSpawn(static_cast<Biomes::Kind>(b), Biomes::Group::Creature, r) == id) found = true;
                    if (EntityManager::pickSpawn(static_cast<Biomes::Kind>(b), Biomes::Group::Monster, r) == id) found = true;
                }
                if (found) { note("biome"); break; }
            }

            if (where.empty()) where = "put by hand";
            return where;
        };

        // The box is printed as the game uses it: what the table holds
        // is the model's own size, and the scale is what turns that
        // into Minecraft's hitbox.
        std::printf("%-16s %-9s %-8s %4s %5s %5s %6s %6s %5s %-22s %s\n",
                    "SPECIES", "WORLD", "CLASS", "HP", "W", "H", "SPEED", "MELEE",
                    "SHOT", "DROPS", "WHERE");

        for (int i = 0; i < mobTypeCount(); ++i)
        {
            const MobId id = static_cast<MobId>(i);
            const MobType& t = mobType(id);

            std::string drops = nameOf(t.drop);
            if (t.secondDrop != Blocks::Air)
            {
                drops += "+";
                drops += nameOf(t.secondDrop);
            }

            const char* world = t.dimension == Dimension::Nether ? "nether"
                              : t.dimension == Dimension::End    ? "end"
                                                                 : "overworld";

            std::printf("%-16s %-9s %-8s %4d %5.2f %5.2f %6.1f %6d %5d %-22s %s\n",
                        t.name, world,
                        t.spawnClass == SpawnClass::Hostile ? "hostile" : "passive",
                        t.maxHealth, t.width * t.modelScale, t.height * t.modelScale,
                        t.walkSpeed,
                        t.attackDamage, t.arrowDamage, drops.c_str(),
                        whereItLives(id).c_str());
        }

        std::printf("\n%-16s %s\n", "SPECIES", "HOW IT BEHAVES");
        for (int i = 0; i < mobTypeCount(); ++i)
        {
            const MobId id = static_cast<MobId>(i);
            const MobType& t = mobType(id);

            std::string how;
            auto note = [&how](const std::string& what)
            {
                if (!how.empty()) how += " ";
                how += what;
            };

            if (t.neutral) note("neutral");
            if (t.boss) note("boss");
            if (t.inanimate) note("inanimate");
            if (t.stationary) note("bolted-down");
            if (t.aquatic) note("swims");
            if (t.floats) note("floats");
            if (t.lavaWalker) note("walks-lava");
            if (t.hoverHeight > 0.0f) note("flies");
            if (t.ridesRails) note("rails");
            if (t.rideable) note("rideable");
            if (t.burnsInSunlight) note("burns-at-dawn");
            if (t.fireproof) note("fireproof");
            if (t.fuseSeconds > 0.0f) note("explodes");
            if (t.shootsFire) note("shoots-fire");
            if (t.shootsWind) note("shoots-wind");
            if (t.throwsPotions) note("throws-potions");
            if (t.conjuresFangs) note("conjures-fangs");
            if (t.castsIllusions) note("casts-illusions");
            if (t.breedingFood != Blocks::Air)
                note(std::string("breeds-on-") + nameOf(t.breedingFood));
            if (Mob::tamingFood(id) != Blocks::Air)
                note(std::string("tamed-by-") + nameOf(Mob::tamingFood(id)));
            if (t.experience > 0) note("xp" + std::to_string(t.experience));
            if (how.empty()) how = "walks about";

            std::printf("%-16s %s\n", t.name, how.c_str());
        }

        std::printf("\n%-16s %-14s %4s %4s %5s %s\n",
                    "SPECIES", "SHEET", "W", "H", "BOXES", "SCALE");
        for (int i = 0; i < mobTypeCount(); ++i)
        {
            const MobType& t = mobType(static_cast<MobId>(i));
            std::printf("%-16s %-14s %4d %4d %5d %.3f\n",
                        t.name, *t.texture ? t.texture : "(painted)",
                        t.sheetWidth, t.sheetHeight,
                        static_cast<int>(t.model.size()), t.modelScale);
        }

        std::printf("\n%d species in all.\n", mobTypeCount());
        return 0;
    }

    int printHardnessAudit(const char* path)
    {
        std::ifstream in(path);
        if (!in) return 1;
        std::string id;
        float vanilla = 0.0f;
        int checked = 0, off = 0;
        while (in >> id >> vanilla)
        {
            const StackId stack = RecipeBook::stackNamed(id);
            if (stack == Blocks::Air || isItem(stack)) continue;
            const BlockId block = asBlock(stack);
            const float ours = blockInfo(block).hardness;
            ++checked;
            if (std::fabs(ours - vanilla) > 0.001f)
            {
                ++off;
                std::printf("hard %s %g %g\n", id.c_str(), static_cast<double>(vanilla), static_cast<double>(ours));
            }
        }
        std::printf("%d checked, %d differ\n", checked, off);
        return 0;
    }

    int printToolAudit(const char* path)
    {
        std::ifstream in(path);
        if (!in) return 1;
        std::string id, kind;
        int checked = 0, off = 0;
        std::set<StackId> tagged;
        while (in >> id >> kind)
        {
            const StackId stack = RecipeBook::stackNamed(id);
            if (stack == Blocks::Air || isItem(stack)) continue;
            tagged.insert(stack);
            const Tools::Kind want = kind == "axe" ? Tools::Kind::Axe : kind == "pickaxe" ? Tools::Kind::Pickaxe
                                   : kind == "shovel" ? Tools::Kind::Shovel : Tools::Kind::Hoe;
            ++checked;
            const Tools::Kind ours = Tools::preferredTool(asBlock(stack));
            if (ours != want) { ++off; std::printf("tool %s %s %d\n", id.c_str(), kind.c_str(), static_cast<int>(ours)); }
        }
        for (int block = 1; isBlockId(block); block = nextBlockId(block))
        {
            const Tools::Kind ours = Tools::preferredTool(static_cast<BlockId>(block));
            if (ours == Tools::Kind::None || !isObtainable(static_cast<BlockId>(block))) continue;
            const StackId item = blockDrop(static_cast<BlockId>(block));
            if (tagged.count(static_cast<StackId>(block)) || tagged.count(item)) continue;
            std::printf("extra %s %d\n", RecipeBook::vanillaIdOf(static_cast<StackId>(block)).c_str(), static_cast<int>(ours));
        }
        std::printf("%d checked, %d differ\n", checked, off);
        return 0;
    }

    int printLightAudit(const char* path)
    {
        std::ifstream in(path);
        if (!in) return 1;
        std::string id, kind, level;
        while (in >> id >> kind >> level)
        {
            const StackId stack = RecipeBook::stackNamed(id);
            if (stack == Blocks::Air || isItem(stack)) { std::printf("light %s %s %s none\n", id.c_str(), kind.c_str(), level.c_str()); continue; }
            std::printf("light %s %s %s %d\n", id.c_str(), kind.c_str(), level.c_str(), blockInfo(asBlock(stack)).lightEmission);
        }
        return 0;
    }

    int printStackAudit(const char* path)
    {
        std::ifstream in(path);
        if (!in) return 1;
        std::string id, tool, armour;
        int count = 0, damage = 0, checked = 0, off = 0;
        while (in >> id >> count >> damage >> tool >> armour)
        {
            const StackId stack = RecipeBook::stackNamed(id);
            if (stack == Blocks::Air) continue;
            ++checked;
            if (maxStackOf(stack) != count)
            {
                ++off;
                std::printf("stack %s %d %d\n", id.c_str(), count, maxStackOf(stack));
            }
        }
        std::printf("%d checked, %d differ\n", checked, off);
        return 0;
    }

    int printRecipeAudit(const char* path)
    {
        std::ifstream in(path);
        if (!in) return 1;
        std::string line;
        int checked = 0, missingParts = 0, wrong = 0, right = 0;
        while (std::getline(in, line))
        {
            std::istringstream row(line);
            std::string name, result;
            int count = 0, width = 0, height = 0;
            if (!(row >> name >> result >> count >> width >> height)) continue;
            std::vector<std::string> cells;
            std::string cell;
            auto bare = [](std::string id) { return id.rfind("minecraft:", 0) == 0 ? id.substr(10) : id; };
            while (row >> cell) cells.push_back(bare(cell));
            result = bare(result);
            const StackId wanted = RecipeBook::stackNamed(result);
            ItemStack grid[9];
            bool usable = wanted != Blocks::Air;
            for (size_t k = 0; k < cells.size() && usable; ++k)
            {
                if (cells[k] == "-") continue;
                const StackId part = RecipeBook::stackNamed(cells[k]);
                if (part == Blocks::Air) { usable = false; break; }
                const int x = width > 0 ? static_cast<int>(k) % width : static_cast<int>(k) % 3;
                const int y = width > 0 ? static_cast<int>(k) / width : static_cast<int>(k) / 3;
                grid[y * 3 + x] = ItemStack{ part, 1 };
            }
            if (!usable)
            {
                ++missingParts;
                std::printf("skip %s\n", name.c_str());
                continue;
            }
            ++checked;
            const CraftOutput made = Crafting::match(grid, 3);
            if ((made.id == wanted || (made.id != Blocks::Air && RecipeBook::vanillaIdOf(made.id) == result)) && made.count == count) { ++right; continue; }
            ++wrong;
            std::printf("wrong %s gives %s x%d, wants %s x%d\n", name.c_str(),
                        made.id == Blocks::Air ? "nothing" : RecipeBook::vanillaIdOf(made.id).c_str(), made.count, result.c_str(), count);
        }
        std::printf("%d checked, %d right, %d wrong, %d skipped\n", checked, right, wrong, missingParts);
        for (int i = 0; i < Crafting::tableSize(); ++i)
        {
            const Crafting::TableRecipe table = Crafting::tableRecipe(i);
            const std::string made = RecipeBook::vanillaIdOf(table.result);
            bool covered = false;
            for (const Crafting::VanillaRecipe& recipe : Crafting::vanillaRecipes()) covered = covered || RecipeBook::vanillaIdOf(recipe.result) == made;
            if (!covered) std::printf("extra %s x%d\n", made.c_str(), table.resultCount);
        }
        std::printf("%zu vanilla recipes in use\n", Crafting::vanillaRecipes().size());
        return 0;
    }

    int printIdAudit(const char* path)
    {
        std::FILE* list = std::fopen(path, "r");
        if (!list) return 1;
        char kind[16], id[128];
        int known = 0, missing = 0;
        while (std::fscanf(list, "%15s %127s", kind, id) == 2)
        {
            if (RecipeBook::stackNamed(id) != Blocks::Air) { ++known; continue; }
            std::printf("missing %s %s\n", kind, id);
            ++missing;
        }
        std::fclose(list);
        for (int block = 1; isBlockId(block); block = nextBlockId(block))
            if (displayName(static_cast<StackId>(block)) && isObtainable(static_cast<BlockId>(block)))
                std::printf("name block %d %s\n", block, displayName(static_cast<StackId>(block)));
        for (StackId item = Items::FIRST; item < Items::Count; ++item)
            if (displayName(item)) std::printf("name item %d %s\n", static_cast<int>(item), displayName(item));
        static const char* BOOKS[4] = { "crafting", "smelting", "blasting", "smoking" };
        for (int book = 0; book < 4; ++book)
            for (const RecipeBook::Recipe& recipe : RecipeBook::recipes(static_cast<RecipeBook::Book>(book)))
                std::printf("recipe %s %s\n", BOOKS[book], RecipeBook::vanillaIdOf(recipe.result).c_str());
        for (int block = 1; isBlockId(block); block = nextBlockId(block))
            for (const Stonecutting::Option& option : Stonecutting::optionsFor(static_cast<StackId>(block)))
                std::printf("cut %s %s %d\n", RecipeBook::vanillaIdOf(static_cast<StackId>(block)).c_str(), RecipeBook::vanillaIdOf(option.result).c_str(), option.count);
        for (int kind = 0; kind < mobTypeCount(); ++kind)
        {
            const MobType& type = mobType(static_cast<MobId>(kind));
            std::printf("mob %s|%s|%d|%s|%d\n", type.name, type.drop == Blocks::Air ? "-" : RecipeBook::vanillaIdOf(type.drop).c_str(), type.dropCount,
                        type.secondDrop == Blocks::Air ? "-" : RecipeBook::vanillaIdOf(type.secondDrop).c_str(), type.secondDropCount);
        }
        std::printf("ids known %d, missing %d\n", known, missing);
        return 0;
    }

    int printBlockAudit(uint32_t seed)
    {
        std::set<int> reachable;

        auto sweep = [&reachable](const WorldGen& gen, int cx, int cz, int reach)
        {
            for (int z = cz - reach; z <= cz + reach; ++z)
                for (int x = cx - reach; x <= cx + reach; ++x)
                {
                    Chunk chunk(ChunkPos{ x, z });
                    gen.generate(chunk);
                    for (int y = Chunk::MIN_Y; y < Chunk::MAX_Y; ++y)
                        for (int lx = 0; lx < Chunk::SX; ++lx)
                            for (int lz = 0; lz < Chunk::SZ; ++lz)
                                reachable.insert(chunk.getBlock(lx, y, lz));
                }
        };

        const WorldGen over(seed);
        const WorldGen nether(seed, Dimension::Nether);
        const WorldGen end(seed, Dimension::End);

        std::printf("Walking to every structure...\n");

        // Ordinary terrain first, in all three dimensions.
        sweep(over, 0, 0, 6);
        sweep(nether, 0, 0, 4);
        sweep(end, 0, 0, 4);

        // Then each structure, by name.
        for (int k = 0; k < static_cast<int>(WorldGen::Landmark::Count); ++k)
        {
            const WorldGen::Landmark kind = static_cast<WorldGen::Landmark>(k);
            const Structures::Spot spot = over.nearestLandmark(
                kind, 0, 0, kind == WorldGen::Landmark::WoodlandMansion ? 2 : 8);
            if (spot.exists) sweep(over, spot.chunkX, spot.chunkZ, 2);
        }

        {
            // A village, which is where the farmland, the crops and
            // the paths are. Left out, the audit called all three
            // unreachable -- a sampling accident, not a fact.
            const Village::Site village = over.nearestVillage(0, 0, 6);
            if (village.exists)
                sweep(over, village.x / Structures::CHUNK, village.z / Structures::CHUNK, 3);
        }

        const Structures::Spot wreck = over.nearestShipwreck(0, 0, 14);
        if (wreck.exists) sweep(over, wreck.chunkX, wreck.chunkZ, 2);

        const Structures::Spot monument = over.nearestMonument(0, 0, 14);
        if (monument.exists) sweep(over, monument.chunkX, monument.chunkZ, 2);

        const Structures::Spot city = over.nearestAncientCity(0, 0, 6);
        if (city.exists) sweep(over, city.chunkX, city.chunkZ, 2);

        const Structures::Spot bastion = nether.nearestBastion(0, 0, 6);
        if (bastion.exists) sweep(nether, bastion.chunkX, bastion.chunkZ, 2);

        const Structures::Spot endCity = end.nearestEndCity(0, 0, 40);
        if (endCity.exists) sweep(end, endCity.chunkX, endCity.chunkZ, 2);

        // A trial chamber, which is where the tuff bricks, the
        // spawners and the vaults are. Left out, the audit called all
        // four of those unreachable -- a sampling accident, like the
        // village was.
        {
            const TrialChamber::Site chamber = over.nearestChamber(0, 0, 8);
            if (chamber.exists)
                sweep(over, chamber.x / Structures::CHUNK,
                      chamber.z / Structures::CHUNK, 3);
        }

        // Somewhere the sea freezes. Walked to on its own rather than
        // left to the biome sweep below: the temperature runs on a
        // noise six hundred blocks across, so the odds of the first
        // snowy chunk a walk finds happening to sit on a coast are
        // poor -- and ice is only ever on a coast.
        for (int ring = 0; ring < 400; ++ring)
        {
            bool found = false;
            for (int step = 0; step < 16 && !found; ++step)
            {
                const float angle = step * 0.3927f;
                const int cx = static_cast<int>(std::cos(angle) * ring);
                const int cz = static_cast<int>(std::sin(angle) * ring);
                const int wx = cx * Chunk::SX + 8;
                const int wz = cz * Chunk::SZ + 8;
                if (!over.freezesAt(wx, wz)) continue;
                if (over.surfaceHeight(wx, wz) >= WorldGen::SEA_LEVEL) continue;
                sweep(over, cx, cz, 1);
                found = true;
            }
            if (found) break;
        }

        // And one chunk of every biome, walked out to the same way.
        // Ice only ever appears where it is cold, and a seed whose
        // nearest snow is a hundred chunks off would otherwise have
        // the audit report the game is missing it.
        for (int k = 0; k <= static_cast<int>(Biome::Swamp); ++k)
        {
            const Biome wanted = static_cast<Biome>(k);

            // Four places in each, not one. A biome is not uniform:
            // ice only forms where cold water reaches the surface,
            // and the first snowy chunk a walk finds is as likely to
            // be the middle of a snowfield as the edge of a lake.
            int found = 0;
            for (int ring = 0; ring < 260 && found < 4; ++ring)
                for (int step = 0; step < 8 && found < 4; ++step)
                {
                    const float angle = step * 0.785398f;
                    const int cx = static_cast<int>(std::cos(angle) * ring);
                    const int cz = static_cast<int>(std::sin(angle) * ring);
                    if (over.biomeAt(cx * Chunk::SX + 8, cz * Chunk::SZ + 8) != wanted)
                        continue;
                    sweep(over, cx, cz, 2);
                    ++found;
                }
        }

        {
            bool found = false;
            for (int ring = 0; ring < 400 && !found; ring += 2)
                for (int step = 0; step < 32 && !found; ++step)
                {
                    const float angle = step * 0.19635f;
                    const int cx = static_cast<int>(std::cos(angle) * ring);
                    const int cz = static_cast<int>(std::sin(angle) * ring);
                    if (over.biomeAt(cx * Chunk::SX + 8, cz * Chunk::SZ + 8) != Biome::MushroomFields) continue;
                    sweep(over, cx, cz, 3);
                    found = true;
                }
        }

        {
            int sx = 0, sz = 0;
            Structures::nearestStronghold(0, 0, seed, sx, sz);
            sweep(over, sx / Structures::CHUNK, sz / Structures::CHUNK, 2);
        }

        // The two that go down by the spread rather than a grid, so
        // there is no "nearest" to ask: walked out to until one turns
        // up. Without this the audit reported the monster spawner
        // unreachable, which was a sampling accident rather than a
        // fact about the game.
        for (int ring = 0, found = 0; ring <= 60 && found < 2; ++ring)
            for (int cz = -ring; cz <= ring && found < 2; ++cz)
                for (int cx = -ring; cx <= ring && found < 2; ++cx)
                {
                    if (ring > 0 && std::abs(cx) != ring && std::abs(cz) != ring) continue;
                    if (!Structures::spreadAt(cx, cz, seed, WorldGen::MINESHAFT_SALT,
                                              WorldGen::MINESHAFT_CHANCE))
                        continue;
                    sweep(over, cx, cz, 2);
                    ++found;
                }

        {
            const Structures::Spot fort =
                Structures::nearest(Structures::NETHER_FORTRESS, 0, 0, seed, 6);
            if (fort.exists) sweep(nether, fort.chunkX, fort.chunkZ, 2);
        }

        // What a mob leaves on the ground. A wither skeleton's skull
        // is a block, and the only route to one is killing the thing
        // that is wearing it -- which nothing above can see.
        for (int m = 0; m < mobTypeCount(); ++m)
        {
            const MobType& type = mobType(static_cast<MobId>(m));
            if (isBlockStack(type.drop)) reachable.insert(type.drop);
            if (isBlockStack(type.secondDrop)) reachable.insert(type.secondDrop);
        }

        {
            std::vector<StackId> broken;
            for (int id : reachable)
            {
                const StackId drop = blockDrop(static_cast<BlockId>(id));
                if (isBlockStack(drop) && drop != Blocks::Air) broken.push_back(drop);
            }
            for (StackId drop : broken) reachable.insert(drop);
        }

        const int generated = static_cast<int>(reachable.size());

        // What the recipe book makes, and what a furnace makes of
        // what it makes. Smelting matters as much as crafting here:
        // bricks and dry sponge have no other route into the game.
        int crafted = 0;

        // Held in one vector and searched in that one vector.
        // Written as std::find(everyOutput().begin(), everyOutput().end(), id)
        // this built two separate vectors and compared an iterator
        // into the first against an iterator into the second, which
        // is undefined and in practice matched nearly every block
        // there is. The whole block half of this audit reported
        // "(none)" for months because of it, which is worse than
        // having no audit at all: it said the thing was checked.
        const std::vector<StackId> outputs = Crafting::everyOutput();

        std::vector<StackId> made = outputs;
        for (int b = 0; isBlockId(b); b = nextBlockId(b))
            made.push_back(static_cast<StackId>(b));

        for (StackId id : made)
        {
            if (isBlockStack(id) && !reachable.count(id) &&
                std::find(outputs.begin(), outputs.end(), id) != outputs.end())
            { reachable.insert(id); ++crafted; }

            const StackId fired = Smelting::resultOf(id);
            if (fired != Blocks::Air && isBlockStack(fired) && !reachable.count(fired))
            { reachable.insert(fired); ++crafted; }
        }

        std::printf("  %d block ids appear in the world, %d more are crafted.\n\n",
                    generated, crafted);

        // What is left has to be a runtime state: a block the game
        // swaps in while something is happening, which no generator
        // writes and no recipe makes. Each one is listed by hand,
        // because "it is probably fine" is how the swamp blocks sat
        // unreachable for a week.
        std::printf("  %-26s %s\n", "unreachable", "why that is right");
        std::printf("  %-26s %s\n", "-----------", "------------------");

        int unexplained = 0;
        for (int b = 1; isBlockId(b); b = nextBlockId(b))
        {
            const BlockId id = static_cast<BlockId>(b);
            if (reachable.count(b)) continue;

            const char* why = nullptr;
            if (isDoor(id))                       why = "the other half, or the open state";
            else if (isTrapdoor(id))              why = "another facing, half or the open state";
            else if (isSapling(id))               why = "dropped by leaves of its tree";
            else if (isStrippedLog(id))           why = "a log with an axe used on it";
            else if (isConcrete(id))              why = "concrete powder that touched water";
            else if (isPinkPetals(id))            why = "petals with more set down on them";
            else if (id == Blocks::MangrovePropaguleHanging)
                                                  why = "hangs under mangrove leaves";
            else if (id == Blocks::WeepingVinesPlant || id == Blocks::TwistingVinesPlant)
                                                  why = "the stalk of a vine longer than one block";
            else if (isLadder(id) || isStairs(id) || isRail(id) ||
                     isSign(id) || isFrame(id))
                                                  why = "another facing of a crafted block";
            else if (isSlabBlock(id) && slabHalf(id) != 0)
                                                  why = "a slab set in the top half, or two set together";
            else if (isFenceGate(id))             why = "another facing, or the gate swung open";
            else if (slabMaterial(id) == PETRIFIED_SLAB) why = "creative only, as in Minecraft";
            else if (isInfested(id))              why = "creative only, as in Minecraft";
            else if (isFamilyButton(id) || isPlate(id) || isFamilyLever(id))
                                                  why = "set on a wall or ceiling, turned, or pressed";
            else if (isWallTorch(id))             why = "a torch set against a wall";
            else if (isSnowLayer(id))             why = "more snow set on a layer, or snowfall piling up";
            else if (blockAxis(id) != 0)          why = "a log or pillar set against the side of a block, lying down";
            else if (glazedTurn(id) != 0)         why = "glazed terracotta set down facing another way";
            else if (lanternHangs(id))            why = "a lantern hung under a block";
            else if (hopperFacing(id) >= 0)       why = "a hopper placed against the side of a block";
            else if (isDispenser(id) || isDropper(id) || isObserver(id)) why = "a dispenser, dropper or observer turned to face its placer";
            else if (isRailSlope(id))            why = "a rail climbing to the rail a block above";
            else if (doorHinged(id))             why = "a door hung the other way to pair with the door beside it";
            else if (frameLay(id) != 0)           why = "an item frame laid on a floor or hung from a ceiling";
            else if (id >= Blocks::PickleFirst && id <= Blocks::PickleLast) why = "sea pickles grouped or left out of the water";
            else if (vineMask(id) != 0 || (id >= Blocks::VineMaskFirst && id <= Blocks::VineMaskLast)) why = "vines hung on particular faces of their cell";
            else if (shelfMasked(id))            why = "a chiseled bookshelf with books in particular slots";
            else if (anvilAlongX(id) || id == Blocks::StonecutterTurned || (id >= Blocks::GrindstoneTurnFirst && id <= Blocks::GrindstoneTurnLast) ||
                     (id >= Blocks::LecternTurnFirst && id <= Blocks::LecternTurnLast) || (id >= Blocks::BarrelTurnFirst && id <= Blocks::BarrelTurnLast))
                                                  why = "a workstation turned to face whoever placed it";
            else if (id == Blocks::FarmlandDry)   why = "farmland with no water near it";
            else if (id == Blocks::CampfireUnlit || id == Blocks::SoulCampfireUnlit) why = "a campfire put out with a shovel or water";
            else if (isHead(id))                  why = "a head set down turned, or on a wall; creative only bar the wither skull";
            else if (id == Blocks::BambooShoot)   why = "bamboo set on the ground, before it grows";

            // A crop is sown, not set down, and the eight ids it
            // spans are the eight stages of it growing.
            else if (isCrop(id))                  why = "a crop, sown rather than placed";
            else if (isCocoa(id))                 why = "a pod on a jungle trunk";

            // The ones that keep what they are holding in their id.
            else if (isComposter(id))             why = "a composter with something rotting in it";
            else if (isCauldron(id))              why = "a cauldron with water in it";
            else if (isAnyCauldron(id))           why = "a cauldron with lava or powder snow in it";
            else if (isCake(id))                  why = "a cake set down and eaten from";
            else if (id == Blocks::LecternBook)   why = "a lectern with a book on it";
            else if (isCandle(id))                why = "candles set down together, or lit";
            else if (isCandleCake(id))            why = "a candle set on a whole cake";
            else if (id == Blocks::Bed)           why = "a bed from a world saved before beds had colours";
            else if (isColourBed(id))             why = "the head, or another facing, of a bed";
            else if (isChestFamily(id))           why = "another facing, a joined half, or a trapped chest held open";
            else if (isLightningRod(id))          why = "a rod set on another face, or one lightning has just struck";
            else if (isTorchflowerCrop(id) || id == Blocks::Torchflower)
                                                  why = "torchflower seeds sown and grown";
            else if (isPitcherCrop(id) || doublePlantKind(id) == DoublePlant::PitcherPlant)
                                                  why = "a pitcher pod sown and grown";
            else if (id == Blocks::WitherRose)    why = "where something dies near the wither";
            else if (isPotted(id))                why = "a plant set in a flower pot";
            else if (isCaveVine(id))              why = "a cave vine growing on, with or without berries";
            else if (isAttachedStem(id))          why = "a ripe stem joined to the fruit it grew";
            else if (isCarvedPumpkin(id) || isJackOLantern(id))
                                                  why = "a pumpkin carved with shears, or set down facing another way";
            else if (isHive(id))                  why = "another facing, or honey building up; nests grow on plains and forest trees";
            else if (isSweetBerryBush(id))        why = "sweet berries planted and growing";
            else if (isDeadCoralPlant(id) || isDeadCoralFan(id) || isDeadCoralWallFan(id))
                                                  why = "living coral that dried out out of the water";
            else if (isTurtleEgg(id))             why = "laid on sand by turtles fed seagrass, then cracking";
            else if (isFrostedIce(id))            why = "water frozen under frost walker boots, melting";
            else if (isDiode(id))                 why = "a placed one turned, set or lit by power";
            else if (isDaylightDetector(id))      why = "a placed detector inverted by hand or lit by the sun";
            else if (id == Blocks::TargetLit)     why = "a target just struck by an arrow";
            else if (isTripwire(id))              why = "string laid on the ground";
            else if (isTripwireHook(id))          why = "a tripwire hook hung on a wall";
            else if (isChain(id) || isEndRod(id)) why = "set along another axis or facing";
            else if (isFire(id))                  why = "lit with flint and steel, or spreading and burning down";
            else if (isRespawnAnchor(id))         why = "an anchor charged with glowstone";
            else if (isBell(id))                  why = "a bell hung facing another way";
            else if (id == Blocks::DragonEgg)     why = "left on the exit portal when the dragon dies";
            else if (id == Blocks::HeavyCore)     why = "a prize from an ominous vault";
            else if (isSuspicious(id))            why = "buried in pyramids, wells and ruins, and dusted by a brush";
            else if (isDecoratedPot(id))          why = "a pot set down facing another way";
            else if (isLoom(id))                  why = "a loom set down facing another way";
            else if (isSculkVein(id))             why = "sculk vein on another face";
            else if (isCreativeOnly(id))          why = "creative only, as in Minecraft";
            else if (isCalibratedSensor(id))      why = "a calibrated sensor facing another way, or one that just heard something";
            else if (isBanner(id))                why = "a banner set down facing another way, or hung on a wall";
            else if (isSnifferEgg(id))            why = "a sniffer egg cracking as it nears hatching";
            else if (id == Blocks::Frogspawn)     why = "laid on still water by frogs fed slimeballs";
            else if (isChiseledBookshelf(id))     why = "a shelf with books in it, or facing another way";
            else if (isAnyCoralWallFan(id))       why = "a coral fan set against another face";
            else if (isBigDripleaf(id) || isBigDripleafStem(id) || isSmallDripleaf(id))
                                                  why = "another facing, tilt or half of a dripleaf";
            else if (isGlowLichen(id))            why = "glow lichen on another face";
            else if (isDoublePlant(id))           why = "the top half of a tall plant, or bone meal on grass or fern";
            else if (id == Blocks::SmokerLit || id == Blocks::BlastFurnaceLit)
                                                  why = "a furnace that is burning";
            else if (id == Blocks::NoteBlockLit || id == Blocks::ObserverLit)
                                                  why = "the powered state of a block";

            // Held as an item and laid down as a block.
            else if (id == Blocks::RedstoneDust)  why = "dust, which is an item in the hand";
            else if (id == Blocks::MelonStem0)    why = "sown from a melon seed";

            // The one block in the game a mob makes rather than the
            // world or the bench.
            else if (isFroglight(id))             why = "left by a frog that ate a magma cube";
            else if (isPistonBody(id) && !pistonOut(id) && pistonFacing(id) >= 4)
                                                  why = "a piston placed pointing up or down";
            else if (isPiston(id) || isPistonHead(id))
                                                  why = "a piston mid-stroke";
            else if (id == Blocks::FurnaceLit)    why = "a furnace that is burning";
            else if (furnaceFacing(id) != 0)      why = "another facing of a crafted block";
            else if (id == Blocks::BarrelOpen)    why = "a barrel somebody has open";
            else if (isFluid(id))                 why = "water or lava running from a source";
            else if (isAmethystGrowth(id))        why = "grows on budding amethyst";
            else if (id == Blocks::NetherWart0 || id == Blocks::NetherWart1)
                                                  why = "nether wart still growing";
            else if (id == Blocks::AnvilChipped || id == Blocks::AnvilDamaged)
                                                  why = "an anvil worn down by use";
            else if (id == Blocks::CopperBulbPowered || id == Blocks::CopperBulbLitPowered)
                                                  why = "the powered state of a block";
            else if (id == Blocks::SculkCatalystBloom)
                                                  why = "a catalyst blooming after a death";
            else if (id == Blocks::VaultEjecting || id == Blocks::OminousVaultEjecting)
                                                  why = "a vault giving up its loot";
            else if (id == Blocks::TrialSpawnerActiveOminous || id == Blocks::TrialSpawnerEjecting ||
                     id == Blocks::TrialSpawnerEjectingOminous || id == Blocks::TrialSpawnerSpentOminous)
                                                  why = "a spawner part way through its waves";
            else if (id == Blocks::TntPrimed)     why = "TNT that has been lit";
            else if (id == Blocks::NetherPortal || id == Blocks::EndPortal)
                                                  why = "a portal the player opened";
            else if (id == Blocks::EndGateway)    why = "the ring the End is built with";
            else if (id == Blocks::EndPortalFrameFilled)
                                                  why = "a frame with an eye put in it";
            else if (id == Blocks::RedstoneDustLit || id == Blocks::RedstoneTorchOff ||
                     id == Blocks::LeverOn || id == Blocks::ButtonOn ||
                     id == Blocks::RedstoneLampLit || id == Blocks::CopperBulbLit ||
                     id == Blocks::CrafterLit || id == Blocks::SculkSensorLit)
                                                  why = "the powered state of a block";
            else if (id == Blocks::TrialSpawnerActive || id == Blocks::TrialSpawnerSpent)
                                                  why = "a spawner part way through its waves";
            else if (id == Blocks::VaultOpen || id == Blocks::OminousVaultOpen)
                                                  why = "a vault that has been opened";
            else if (isCopper(id))                why = "copper the player placed and weathered";

            if (why) { std::printf("  %-26s %s\n", blockInfo(id).name, why); continue; }

            std::printf("  %-26s *** NOTHING MAKES THIS ***\n", blockInfo(id).name);
            ++unexplained;
        }

        // ------------------------------------------------------------
        // The same question for items.
        // ------------------------------------------------------------
        std::set<int> haveItem;

        // What falls out of a block you can get.
        for (int b = 0; isBlockId(b); b = nextBlockId(b))
            if (reachable.count(b))
            {
                const StackId drop = blockDrop(static_cast<BlockId>(b));
                if (drop != Blocks::Air) haveItem.insert(drop);

                // A crop does not drop what it is; it drops what it
                // grew. blockDrop cannot say that, so ask the thing
                // that decides it.
                if (isCrop(static_cast<BlockId>(b)))
                    for (uint32_t roll = 0; roll < 4; ++roll)
                    {
                        const Farming::Harvest cut =
                            Farming::harvestOf(static_cast<BlockId>(b), roll);
                        if (cut.firstCount > 0) haveItem.insert(cut.first);
                        if (cut.secondCount > 0) haveItem.insert(cut.second);
                    }
            }

        // What a mob leaves.
        for (int m = 0; m < mobTypeCount(); ++m)
        {
            const MobType& type = mobType(static_cast<MobId>(m));
            if (type.drop != Blocks::Air) haveItem.insert(type.drop);
            if (type.secondDrop != Blocks::Air) haveItem.insert(type.secondDrop);
        }

        // What a recipe or a furnace makes.
        for (StackId id : Crafting::everyOutput()) haveItem.insert(id);
        for (StackId id : Stonecutting::everyOutput()) haveItem.insert(id);
        for (StackId id : Smithing::everyOutput()) haveItem.insert(id);
        for (int i = 0; i < static_cast<int>(Items::Count); ++i)
        {
            const StackId fired = Smelting::resultOf(static_cast<StackId>(i));
            if (fired != Blocks::Air) haveItem.insert(fired);
        }
        for (int b = 0; isBlockId(b); b = nextBlockId(b))
        {
            const StackId fired = Smelting::resultOf(static_cast<StackId>(b));
            if (fired != Blocks::Air) haveItem.insert(fired);
        }

        // What is in a chest somewhere in the world.
        for (int h = 0; h <= static_cast<int>(WorldGen::Hoard::TrialChamber); ++h)
            for (int n = 0; n < 40; ++n)
                for (const StructureLoot::Stack& stack : StructureLoot::rollFor(
                         static_cast<WorldGen::Hoard>(h), n * 7, 50, n * 11, seed))
                    haveItem.insert(stack.id);

        for (int t = 0; t < EntityLoot::tableCount(); ++t)
            if (std::string(EntityLoot::tableName(t)).rfind("chests/", 0) == 0)
                for (int n = 0; n < 60; ++n)
                    for (const ItemStack& stack : EntityLoot::fillChest(EntityLoot::tableName(t), static_cast<uint32_t>(n * 7919 + t), 27))
                        if (!stack.empty()) haveItem.insert(stack.id);

        for (Village::Kind kind : { Village::Kind::Home, Village::Kind::Blacksmith,
                                    Village::Kind::Library, Village::Kind::Butcher })
            for (int n = 0; n < 40; ++n)
                for (const VillageLoot::Stack& stack :
                         VillageLoot::rollFor(kind, n * 5, 70, n * 3, seed))
                    haveItem.insert(stack.id);

        // And what a vault pays out.
        for (int n = 0; n < 40; ++n)
        {
            for (const Trial::Stack& stack : Trial::vaultLoot(n * 3, 40, n * 5, seed))
                haveItem.insert(stack.id);
            for (const Trial::Stack& stack : Trial::ominousVaultLoot(n * 3, 40, n * 5, seed))
                haveItem.insert(stack.id);
        }

        std::printf("\n  %-26s %s\n", "item not in any table", "where it comes from");
        std::printf("  %-26s %s\n", "---------------------", "--------------------");

        int lostItems = 0;
        for (int i = static_cast<int>(Items::FIRST); i < static_cast<int>(Items::Count); ++i)
        {
            if (haveItem.count(i)) continue;

            // Some things are made by doing rather than by a table,
            // and a table is all this can read. Each one is named
            // here with what you do to get it.
            const char* byHand = nullptr;
            if (i == static_cast<int>(Items::Potion) || i == static_cast<int>(Items::SplashPotion) ||
                i == static_cast<int>(Items::LingeringPotion))
                byHand = "brewed at a stand";
            else if (i == static_cast<int>(Items::WaterBucket) ||
                     i == static_cast<int>(Items::LavaBucket))
                byHand = "a bucket dipped in it";
            else if (i == static_cast<int>(Items::TrialKey) ||
                     i == static_cast<int>(Items::OminousTrialKey))
                byHand = "paid out by a spawner that has finished its waves";
            else if (i == static_cast<int>(Items::Egg))
                byHand = "laid by a chicken every few minutes";
            else if (i == static_cast<int>(Items::MilkBucket))
                byHand = "a bucket used on a cow";
            else if (i == static_cast<int>(Items::Trident))
                byHand = "carried by a drowned about one time in eight";
            else if (woodOfSignItem(static_cast<StackId>(i)) > 0)
                byHand = "the sign recipe in that wood's planks";
            else if (i == static_cast<int>(Items::TorchflowerSeeds) || i == static_cast<int>(Items::PitcherPod))
                byHand = "dug up by a sniffer";
            else if (i == static_cast<int>(Items::NautilusShell))
                byHand = "dropped by a drowned now and then";
            else if (i == static_cast<int>(Items::TurtleScute))
                byHand = "shed by a baby turtle as it grows up";
            else if (i == static_cast<int>(Items::PowderSnowBucket))
                byHand = "a bucket used on powder snow";
            else if (i >= static_cast<int>(Items::ChainmailHelmet) && i <= static_cast<int>(Items::ChainmailBoots))
                byHand = "sold by armorers; there is no recipe for it";
            else if (i == static_cast<int>(Items::TippedArrow))
                byHand = "dropped by strays, as arrows of slowness";
            else if (i == static_cast<int>(Items::TropicalFish))
                byHand = "caught with a fishing rod";
            else if (i == static_cast<int>(Items::GlobeBannerPattern))
                byHand = "sold by a cartographer at master level";
            else if (i == static_cast<int>(Items::FilledMap))
                byHand = "an empty map used, or one copied at a cartography table";
            else if (i == static_cast<int>(Items::TideTemplate))
                byHand = "dropped by an elder guardian now and then";
            else if (mobInBucket(static_cast<StackId>(i)) != MobId::Count)
                byHand = "a water bucket used on the creature in it";
            else if (i == static_cast<int>(Items::WrittenBook))
                byHand = "a book and quill signed, or a signed one copied";
            else if (i == static_cast<int>(Items::KnowledgeBook) || i == static_cast<int>(Items::CommandBlockMinecart) ||
                     i == static_cast<int>(Items::SpawnEgg) || i == static_cast<int>(Items::DebugStick))
                byHand = "creative only, as in Minecraft";
            else if (i == static_cast<int>(Items::EnchantedBook))
                byHand = "a book enchanted at the table, fished up, or bought from a librarian";
            else if (Discs::discOf(static_cast<StackId>(i)) >= 0 && Discs::creeperDrops(Discs::discOf(static_cast<StackId>(i))))
                byHand = "dropped by a creeper killed by a skeleton's arrow";
            else if (i == static_cast<int>(Items::MusicDiscFirst + 15))
                byHand = "brushed out of the gravel in trail ruins";
            else if (i == static_cast<int>(Items::ArmadilloScute))
                byHand = "shed by armadillos every few minutes, or brushed off one";
            else if (i == static_cast<int>(Items::RabbitFoot))
                byHand = "dropped by a rabbit one time in ten";
            else if (i == static_cast<int>(Items::DragonsBreath))
                byHand = "a glass bottle held in the dragon's breath";
            else if (i >= static_cast<int>(Items::WayfinderTemplate) && i <= static_cast<int>(Items::HostTemplate))
                byHand = "brushed out of the gravel in trail ruins";
            else if (i >= static_cast<int>(Items::AnglerSherd) && i <= static_cast<int>(Items::SnortSherd))
                byHand = "brushed out of suspicious sand or gravel, or won from a vault";

            if (byHand)
            {
                std::printf("  %-26s %s\n", displayName(static_cast<StackId>(i)), byHand);
                continue;
            }

            std::printf("  %-26s *** NOTHING MAKES THIS ***\n",
                        displayName(static_cast<StackId>(i)));
            ++lostItems;
        }
        if (lostItems == 0) std::printf("  (none)\n");

        // ------------------------------------------------------------
        // Recipes you could never perform, and mobs that cannot fight.
        // ------------------------------------------------------------
        // The same two the list above explains: an ingredient that is
        // got by doing rather than by a table is not a dead recipe.
        haveItem.insert(static_cast<int>(Items::Egg));
        haveItem.insert(static_cast<int>(Items::MilkBucket));
        haveItem.insert(static_cast<int>(Items::Trident));
        haveItem.insert(static_cast<int>(Items::WaterBucket));
        haveItem.insert(static_cast<int>(Items::LavaBucket));
        haveItem.insert(static_cast<int>(Items::TorchflowerSeeds));
        haveItem.insert(static_cast<int>(Items::PitcherPod));
        haveItem.insert(static_cast<int>(Blocks::WitherRose));
        haveItem.insert(static_cast<int>(Blocks::CarvedPumpkinFirst + 2));
        haveItem.insert(static_cast<int>(Items::NautilusShell));
        haveItem.insert(static_cast<int>(Items::TurtleScute));
        haveItem.insert(static_cast<int>(Items::ArmadilloScute));
        haveItem.insert(static_cast<int>(Blocks::HeavyCore));
        haveItem.insert(static_cast<int>(Blocks::DragonEgg));
        for (int kind : { 0, 2, 4, 6 }) haveItem.insert(static_cast<int>(headOf(kind, false, 0)));
        for (int k = Items::AnglerSherd; k <= Items::SnortSherd; ++k) haveItem.insert(k);
        for (int k = Items::WayfinderTemplate; k <= Items::HostTemplate; ++k) haveItem.insert(k);
        haveItem.insert(static_cast<int>(Items::TideTemplate));
        haveItem.insert(static_cast<int>(Blocks::Torchflower));
        haveItem.insert(static_cast<int>(doublePlantOf(DoublePlant::PitcherPlant, false)));
        for (int stage = 1; stage < 4; ++stage)
            for (CopperFamily family : { CopperFamily::Block, CopperFamily::Cut, CopperFamily::Chiseled, CopperFamily::Grate,
                                         CopperFamily::Slab, CopperFamily::Bulb, CopperFamily::Door, CopperFamily::Trapdoor })
                haveItem.insert(static_cast<int>(copperBlockOf(family, stage, false)));
        for (int wood = 0; wood < WOOD_COUNT; ++wood)
            if (reachable.count(logOfWood(wood))) haveItem.insert(static_cast<int>(strippedOf(logOfWood(wood))));

        auto obtainable = [&](StackId id)
        {
            return (isBlockStack(id) && reachable.count(id)) || haveItem.count(id);
        };

        std::printf("\n  %-26s %s\n", "recipe asks for", "which nobody can get");
        std::printf("  %-26s %s\n", "---------------", "--------------------");

        int deadRecipes = 0;
        std::set<int> alreadySaid;
        for (StackId need : Crafting::everyIngredient())
        {
            if (obtainable(need) || alreadySaid.count(need)) continue;
            alreadySaid.insert(need);
            std::printf("  %-26s *** DEAD RECIPE ***\n", displayName(need));
            ++deadRecipes;
        }
        if (deadRecipes == 0) std::printf("  (none)\n");

        std::printf("\n  %-26s %s\n", "mob that cannot fight", "");
        std::printf("  %-26s %s\n", "---------------------", "");

        int harmless = 0;
        for (int m = 0; m < mobTypeCount(); ++m)
        {
            const MobId id = static_cast<MobId>(m);
            const MobType& type = mobType(id);

            if (type.spawnClass != SpawnClass::Hostile) continue;
            if (id == MobId::Boat || id == MobId::Minecart) continue;

            // A hostile that hits for nothing and shoots nothing is
            // scenery that walks towards you.
            if (type.attackDamage > 0 || type.arrowDamage > 0 || type.blastDamage > 0)
                continue;

            std::printf("  %-26s *** HARMLESS ***\n", type.name);
            ++harmless;
        }
        if (harmless == 0) std::printf("  (none)\n");

        const bool clean = unexplained == 0 && lostItems == 0 &&
                           deadRecipes == 0 && harmless == 0;
        std::printf("\n%s\n", clean
                    ? "Every block, item, recipe and mob in the game works."
                    : "Some things exist that do not work -- see above.");
        return clean ? 0 : 1;
    }

    // What the world costs to make and to draw, biome by biome.
    //
    // The target this game is built against is a Latitude 3520 with
    // four gigabytes on the lowest settings, and every block added is
    // paid for there. Measuring it is the only way to know: a jungle
    // full of bamboo and a plain full of grass are not the same
    // chunk, and neither is the sea.
    int printCostCheck(uint32_t seed)
    {
        const WorldGen generator(seed);

        struct Place
        {
            const char* name;
            int chunkX, chunkZ;
        };

        // Found by walking out until each biome turns up, so the same
        // seed measures the same ground every time.
        std::vector<Place> places;
        {
            const char* wanted[] = { "Plains", "Forest", "Jungle", "Desert",
                                     "Swamp", "Ocean", "Mountains", "Savanna" };
            for (const char* name : wanted)
            {
                bool found = false;
                for (int ring = 0; ring < 220 && !found; ++ring)
                    for (int step = 0; step < 8 && !found; ++step)
                    {
                        const float angle = step * 0.785398f;
                        const int cx = static_cast<int>(std::cos(angle) * ring);
                        const int cz = static_cast<int>(std::sin(angle) * ring);
                        const char* here = biomeName(
                            generator.biomeAt(cx * Chunk::SX + 8, cz * Chunk::SZ + 8));
                        if (std::strcmp(here, name) != 0) continue;
                        places.push_back(Place{ name, cx, cz });
                        found = true;
                    }
                if (!found) std::printf("  (no %s within range of this seed)\n", name);
            }
        }

        std::printf("\n  %-12s %10s %10s %10s %10s\n",
                    "biome", "gen ms", "mesh ms", "mesh KB", "quads");
        std::printf("  %-12s %10s %10s %10s %10s\n",
                    "-----", "------", "-------", "-------", "-----");

        double worstMesh = 0.0;
        const char* worstName = "";

        for (const Place& place : places)
        {
            constexpr int RUNS = 8;
            double genMs = 0.0, meshMs = 0.0;
            size_t bytes = 0;
            size_t quads = 0;

            for (int run = 0; run < RUNS; ++run)
            {
                Chunk chunk(ChunkPos{ place.chunkX + run, place.chunkZ });

                const auto genStart = std::chrono::steady_clock::now();
                generator.generate(chunk);
                const auto genEnd = std::chrono::steady_clock::now();
                genMs += std::chrono::duration<double, std::milli>(genEnd - genStart).count();

                // The border is filled from the eight neighbours, the
                // same as the real mesher gets. Left as air it draws
                // every face round the edge of the chunk that should
                // have been culled, which on a 16x256 chunk is eight
                // thousand quads of pure measurement error.
                MeshSnapshot snapshot;
                snapshot.pos = chunk.position();
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        Chunk* from = &chunk;
                        Chunk beside(ChunkPos{ chunk.position().x + dx,
                                               chunk.position().z + dz });
                        if (dx != 0 || dz != 0)
                        {
                            generator.generate(beside);
                            from = &beside;
                        }

                        // Only the strip of it that the snapshot can
                        // hold: one block in from each side.
                        const int x0 = (dx < 0) ? Chunk::SX - 1 : 0;
                        const int x1 = (dx > 0) ? 0 : Chunk::SX - 1;
                        const int z0 = (dz < 0) ? Chunk::SZ - 1 : 0;
                        const int z1 = (dz > 0) ? 0 : Chunk::SZ - 1;

                        for (int y = Chunk::MIN_Y; y < Chunk::MAX_Y; ++y)
                            for (int z = z0; z <= z1; ++z)
                                for (int x = x0; x <= x1; ++x)
                                {
                                    const int sx = x + dx * Chunk::SX;
                                    const int sz = z + dz * Chunk::SZ;
                                    if (!MeshSnapshot::inRange(sx, y, sz)) continue;
                                    snapshot.blocks[MeshSnapshot::index(sx, y, sz)] =
                                        from->rawBlock(x, y, z);
                                }
                    }

                MeshResult mesh;
                const auto meshStart = std::chrono::steady_clock::now();
                buildChunkMesh(snapshot, mesh);
                const auto meshEnd = std::chrono::steady_clock::now();
                meshMs += std::chrono::duration<double, std::milli>(meshEnd - meshStart).count();

                const size_t floats = mesh.opaqueVertices.size() +
                                      mesh.transparentVertices.size();
                bytes += floats * sizeof(float);
                quads += floats / 10 / 6;
            }

            const double meshAvg = meshMs / RUNS;
            if (meshAvg > worstMesh) { worstMesh = meshAvg; worstName = place.name; }

            std::printf("  %-12s %10.2f %10.2f %10.0f %10zu\n",
                        place.name, genMs / RUNS, meshAvg,
                        static_cast<double>(bytes) / RUNS / 1024.0, quads / RUNS);
        }

        // What a loaded world costs at the distance the lowest
        // settings use. Block data only: the mesh is counted above.
        constexpr int LOW_DISTANCE = 2;
        const int loaded = (LOW_DISTANCE * 2 + 1) * (LOW_DISTANCE * 2 + 1);
        const double blockKb =
            static_cast<double>(loaded) * Chunk::SX * Chunk::SY * Chunk::SZ *
            sizeof(BlockId) / 1024.0;

        std::printf("\n  At the lowest render distance (%d) that is %d chunks,\n",
                    LOW_DISTANCE, loaded);
        std::printf("  %.1f MB of block ids before any mesh.\n", blockKb / 1024.0);
        std::printf("  The heaviest biome to mesh is %s at %.2f ms a chunk.\n",
                    worstName, worstMesh);

        return 0;
    }

    int printSeabedInfo(uint32_t seed)
    {
        const WorldGen generator(seed);

        long long gravel = 0, sand = 0, other = 0;
        long long runs = 0, runBlocks = 0;

        for (int cz = -6; cz <= 6; ++cz)
            for (int cx = -6; cx <= 6; ++cx)
            {
                Chunk chunk(ChunkPos{ cx, cz });
                generator.generate(chunk);

                for (int z = 0; z < Chunk::SZ; ++z)
                {
                    bool inRun = false;
                    for (int x = 0; x < Chunk::SX; ++x)
                    {
                        // Topmost solid block of a column that is under water.
                        int surface = -1;
                        bool submerged = false;
                        for (int y = Chunk::MAX_Y - 1; y > Chunk::MIN_Y; --y)
                        {
                            const BlockId b = chunk.getBlock(x, y, z);
                            if (isWater(b)) submerged = true;
                            if (b != Blocks::Air && !isWater(b)) { surface = y; break; }
                        }
                        if (surface < 0 || !submerged) { inRun = false; continue; }

                        const BlockId top = chunk.getBlock(x, surface, z);
                        if (top == Blocks::Gravel) { ++gravel; ++runBlocks; if (!inRun) { ++runs; inRun = true; } }
                        else { if (top == Blocks::Sand) ++sand; else ++other; inRun = false; }
                    }
                }
            }

        const long long floorTotal = gravel + sand + other;
        std::printf("seabed sample: %lld blocks\n", floorTotal);
        if (floorTotal == 0) { std::printf("  no ocean floor in range\n"); return 0; }

        std::printf("  sand   %5.1f%%\n", 100.0 * sand / floorTotal);
        std::printf("  gravel %5.1f%%\n", 100.0 * gravel / floorTotal);
        std::printf("  other  %5.1f%%\n", 100.0 * other / floorTotal);
        std::printf("  mean gravel run: %.1f blocks (white noise would be ~1.5)\n",
                    runs ? static_cast<double>(runBlocks) / runs : 0.0);
        return 0;
    }

    // Scores seeds for use as the title-screen panorama: dramatic
    // terrain nearby, some water in view, and -- the hard requirement --
    // nothing within ten blocks of where the camera will sit.
    int scoutPanoramaSeeds(int count)
    {
        struct Candidate
        {
            uint32_t seed; int cx, cz, cameraY;
            float score, relief, water;
        };
        std::vector<Candidate> best;

        // A handful of spots per seed, so a good seed is not thrown away
        // because the origin happens to sit in the sea.
        const int OFFSETS[][2] = { { 0, 0 }, { 300, 120 }, { -260, 340 },
                                   { 520, -180 }, { -420, -500 } };

        for (int i = 0; i < count; ++i)
        {
            const uint32_t seed = 1000u + static_cast<uint32_t>(i) * 7919u;
            const WorldGen generator(seed);

            for (const auto& offset : OFFSETS)
            {
                const int cx = offset[0];
                const int cz = offset[1];

                int highest = 0;
                for (int dz = -16; dz <= 16; dz += 4)
                    for (int dx = -16; dx <= 16; dx += 4)
                        highest = std::max(highest, generator.surfaceHeight(cx + dx, cz + dz));
                const int cameraY = highest + 14;

                // Hard requirement: ten clear blocks around the camera,
                // with seven more allowed for a tree the height map does
                // not know about.
                bool clear = true;
                for (int dz = -10; dz <= 10 && clear; ++dz)
                    for (int dx = -10; dx <= 10 && clear; ++dx)
                    {
                        if (dx * dx + dz * dz > 100) continue;
                        if (generator.surfaceHeight(cx + dx, cz + dz) + 7 > cameraY - 10)
                            clear = false;
                    }
                if (!clear) continue;

                int minHeight = 1000, maxHeight = -1000, water = 0, samples = 0;
                for (int dz = -70; dz <= 70; dz += 3)
                    for (int dx = -70; dx <= 70; dx += 3)
                    {
                        const int h = generator.surfaceHeight(cx + dx, cz + dz);
                        minHeight = std::min(minHeight, h);
                        maxHeight = std::max(maxHeight, h);
                        if (h <= WorldGen::SEA_LEVEL) ++water;
                        ++samples;
                    }

                const float relief = static_cast<float>(maxHeight - minHeight);
                const float waterFraction = static_cast<float>(water) / samples;

                // Mostly land with a bit of coast. All ocean is a flat
                // blue rectangle and all land tends to be a flat green one.
                if (waterFraction > 0.35f) continue;
                const float coastBonus = (waterFraction > 0.04f) ? 14.0f : 0.0f;

                best.push_back({ seed, cx, cz, cameraY, relief + coastBonus,
                                 relief, waterFraction });
            }
        }

        std::sort(best.begin(), best.end(),
                  [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

        std::printf("scouted %d seeds, %d viewpoints usable\n",
                    count, static_cast<int>(best.size()));
        for (size_t i = 0; i < best.size() && i < 10; ++i)
            std::printf("  seed %-10u at %5d,%-5d  camera Y %-4d relief %-4.0f water %3.0f%%\n",
                        best[i].seed, best[i].cx, best[i].cz, best[i].cameraY,
                        best[i].relief, best[i].water * 100.0f);
        return 0;
    }

    int printWorldInfo(uint32_t seed)
    {
        const WorldGen generator(seed);

        {
            // Where a new game actually starts, and whether that spot is
            // dry land -- spawning in the sea is the bug this catches.
            int sx = 0, sy = 0, sz = 0;
            generator.findSpawn(sx, sy, sz);
            const int surface = generator.surfaceHeight(sx, sz);
            std::printf("spawn: %d %d %d  surface %d  biome %s  %s\n",
                        sx, sy, sz, surface, biomeName(generator.biomeAt(sx, sz)),
                        surface > WorldGen::SEA_LEVEL ? "(dry land)" : "(UNDERWATER!)");
        }

        constexpr int RANGE = 1200;
        constexpr int STEP = 6;

        std::map<std::string, int> biomeCounts;
        std::map<int, int> heightBands; // 10-block bands
        int samples = 0;
        int minHeight = 1000, maxHeight = -1000;
        long long heightSum = 0;
        int aboveSea = 0;

        for (int x = -RANGE; x <= RANGE; x += STEP)
        {
            for (int z = -RANGE; z <= RANGE; z += STEP)
            {
                const int height = generator.surfaceHeight(x, z);
                biomeCounts[Biomes::info(generator.kindAt(x, z)).id]++;
                heightBands[(height / 10) * 10]++;
                minHeight = std::min(minHeight, height);
                maxHeight = std::max(maxHeight, height);
                heightSum += height;
                if (height > WorldGen::SEA_LEVEL) ++aboveSea;
                ++samples;
            }
        }

        std::printf("seed %u, %d samples over %d x %d blocks\n", seed, samples, RANGE * 2, RANGE * 2);
        std::printf("height  min %d  max %d  mean %.1f  (sea level %d)\n",
                    minHeight, maxHeight, static_cast<double>(heightSum) / samples, WorldGen::SEA_LEVEL);
        std::printf("land    %.1f%% above sea level\n", 100.0 * aboveSea / samples);

        std::printf("\nheight distribution:\n");
        for (const auto& [band, count] : heightBands)
        {
            const int bar = count * 60 / samples;
            std::printf("  %3d-%3d %5.1f%% %s\n", band, band + 9, 100.0 * count / samples,
                        std::string(bar, '#').c_str());
        }

        std::printf("\nbiomes:\n");
        for (const auto& [name, count] : biomeCounts)
            std::printf("  %-10s %5.1f%%\n", name.c_str(), 100.0 * count / samples);

        // What range do the raw noise fields actually cover? fBm averages
        // octaves together, so it stays far inside [-1,1] and terrain
        // amplitudes have to be calibrated against the real spread.
        const Noise probe(seed + 1);
        double absSum = 0.0, ridgeSum = 0.0;
        float lo = 1.0f, hi = -1.0f, ridgeLo = 1.0f, ridgeHi = 0.0f;
        int n = 0;
        for (int x = -600; x <= 600; x += 3)
            for (int z = -600; z <= 600; z += 3)
            {
                const float v = probe.fbm2D(x * 0.00085f, z * 0.00085f, 5);
                const float r = probe.ridged2D(x * 0.004f, z * 0.004f, 5);
                absSum += std::fabs(v);
                ridgeSum += r;
                lo = std::min(lo, v); hi = std::max(hi, v);
                ridgeLo = std::min(ridgeLo, r); ridgeHi = std::max(ridgeHi, r);
                ++n;
            }
        std::printf("\nraw noise: fbm5 range [%.3f, %.3f] mean|v| %.3f\n", lo, hi, absSum / n);
        std::printf("           ridged5 range [%.3f, %.3f] mean %.3f\n", ridgeLo, ridgeHi, ridgeSum / n);

        return 0;
    }
}

int runSelfTest();   // SelfTest.cpp: headless inventory and crafting checks

// Usage: VoxelEngine [width height] [--autoshot <seconds>] [--nopbr]
//   --autoshot waits for the world to load, saves a screenshot, then exits.
//   --nopbr    starts with resource-pack PBR shading off (toggle in-game with P).
int main(int argc, char** argv)
{
    {
        const std::time_t now = std::time(nullptr);
        const std::tm* local = std::localtime(&now);
        if (local && local->tm_mon == 11 && local->tm_mday >= 24 && local->tm_mday <= 26)
            setChristmasChests(true);
    }
    int width = 1280;
    int height = 720;
    float autoShotDelay = 0.0f;
    bool pbr = true;
    int shaders = -1;
    float timeOverride = -1.0f;
    const char* startupScreen = nullptr;
    const char* cinematicPath = nullptr;
    const char* cinematicExport = nullptr;
    uint32_t seed = 0;
    bool hasSeed = false;
    bool worldInfo = false;
    bool selfTest = false;
    bool seabedInfo = false;
    bool costCheck = false;
    bool packCheck = false;
    bool swimTest = false;
    const char* startAt = nullptr;
    bool blockAudit = false;
    bool mobInfo = false;
    bool structureInfo = false;
    bool oreInfo = false;
    bool villageInfo = false;
    int scoutSeeds = 0;
    const char* panorama = nullptr;
    const char* dimensionName = nullptr;
    bool hostOnStart = false;
    bool buildTest = false;
    bool mobTest = false;
    std::string mobSheetDir;
    bool farmTest = false;
    bool shopTest = false;
    const char* joinAddress = nullptr;
    const char* lanTest = nullptr;

    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--autoshot") == 0 && i + 1 < argc)
        {
            autoShotDelay = static_cast<float>(std::atof(argv[++i]));
        }
        else if (std::strcmp(argv[i], "--nopbr") == 0)
        {
            pbr = false;
        }
        else if (std::strcmp(argv[i], "--shaders") == 0)
        {
            shaders = 1;
        }
        else if (std::strcmp(argv[i], "--noshaders") == 0)
        {
            shaders = 0;
        }
        else if (std::strcmp(argv[i], "--christmas") == 0)
        {
            setChristmasChests(true);
        }
        else if (std::strcmp(argv[i], "--time") == 0 && i + 1 < argc)
        {
            timeOverride = static_cast<float>(std::atof(argv[++i]));
        }
        else if (std::strcmp(argv[i], "--mobsheet") == 0 && i + 1 < argc)
        {
            mobSheetDir = argv[++i];
        }
        else if (std::strcmp(argv[i], "--cinematic-export") == 0 && i + 1 < argc)
        {
            cinematicExport = argv[++i];
        }
        else if (std::strcmp(argv[i], "--cinematic") == 0 && i + 1 < argc)
        {
            cinematicPath = argv[++i];
        }
        else if (std::strcmp(argv[i], "--screen") == 0 && i + 1 < argc)
        {
            startupScreen = argv[++i];
        }
        else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc)
        {
            seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            hasSeed = true;
        }
        else if (std::strcmp(argv[i], "--worldinfo") == 0)
        {
            worldInfo = true;
        }
        else if (std::strcmp(argv[i], "--dim") == 0 && i + 1 < argc)
        {
            dimensionName = argv[++i];
        }
        else if (std::strcmp(argv[i], "--panorama") == 0 && i + 1 < argc)
        {
            panorama = argv[++i];   // seed,x,y,z
        }
        else if (std::strcmp(argv[i], "--scout") == 0 && i + 1 < argc)
        {
            scoutSeeds = std::atoi(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--costcheck") == 0)
        {
            costCheck = true;
        }
        else if (std::strcmp(argv[i], "--seabedinfo") == 0)
        {
            seabedInfo = true;
        }
        else if (std::strcmp(argv[i], "--mobinfo") == 0)
        {
            mobInfo = true;
        }
        else if (std::strcmp(argv[i], "--blockaudit") == 0)
        {
            blockAudit = true;
        }
        else if (std::strcmp(argv[i], "--hardnessaudit") == 0 && i + 1 < argc)
        {
            return printHardnessAudit(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--toolaudit") == 0 && i + 1 < argc)
        {
            return printToolAudit(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--lightaudit") == 0 && i + 1 < argc)
        {
            return printLightAudit(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--recipeaudit") == 0 && i + 1 < argc)
        {
            return printRecipeAudit(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--stackaudit") == 0 && i + 1 < argc)
        {
            return printStackAudit(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--idaudit") == 0 && i + 1 < argc)
        {
            return printIdAudit(argv[++i]);
        }
        else if (std::strcmp(argv[i], "--packcheck") == 0)
        {
            packCheck = true;
        }
        else if (std::strcmp(argv[i], "--structureinfo") == 0)
        {
            structureInfo = true;
        }
        else if (std::strcmp(argv[i], "--oreinfo") == 0)
        {
            oreInfo = true;
        }
        else if (std::strcmp(argv[i], "--villageinfo") == 0)
        {
            villageInfo = true;
        }
        else if (std::strcmp(argv[i], "--selftest") == 0)
        {
            selfTest = true;
        }
        else if (std::strcmp(argv[i], "--farmtest") == 0)
        {
            farmTest = true;
        }
        else if (std::strcmp(argv[i], "--shoptest") == 0)
        {
            shopTest = true;
        }
        else if (std::strcmp(argv[i], "--startat") == 0 && i + 1 < argc)
        {
            startAt = argv[++i];
        }
        else if (std::strcmp(argv[i], "--swimtest") == 0)
        {
            swimTest = true;
        }
        else if (std::strcmp(argv[i], "--mobtest") == 0)
        {
            mobTest = true;
        }
        else if (std::strcmp(argv[i], "--buildtest") == 0)
        {
            buildTest = true;
        }
        else if (std::strcmp(argv[i], "--host") == 0)
        {
            hostOnStart = true;
        }
        else if (std::strcmp(argv[i], "--join") == 0 && i + 1 < argc)
        {
            joinAddress = argv[++i];
        }
        else if (std::strcmp(argv[i], "--lantest") == 0 && i + 1 < argc)
        {
            lanTest = argv[++i];
        }
        else if (argv[i][0] != '-' && i + 1 < argc && argv[i + 1][0] != '-')
        {
            const int requestedWidth = std::atoi(argv[i]);
            const int requestedHeight = std::atoi(argv[i + 1]);
            if (requestedWidth >= 320 && requestedHeight >= 240)
            {
                width = requestedWidth;
                height = requestedHeight;
                ++i;
            }
        }
    }

    if (selfTest) return runSelfTest();
    if (worldInfo) return printWorldInfo(hasSeed ? seed : 12345u);
    if (costCheck) return printCostCheck(hasSeed ? seed : 12345u);
    if (seabedInfo) return printSeabedInfo(hasSeed ? seed : 12345u);
    if (packCheck) return printPackCheck();
    if (mobInfo) return printMobInfo();
    if (blockAudit) return printBlockAudit(hasSeed ? seed : 12345u);
    if (structureInfo) return printStructureInfo(hasSeed ? seed : 12345u);
    if (oreInfo) return printOreInfo(hasSeed ? seed : 12345u);
    if (villageInfo) return printVillageInfo(hasSeed ? seed : 12345u);
    if (scoutSeeds > 0) return scoutPanoramaSeeds(scoutSeeds);

    try
    {
        Packs::activateFromOptions("world");
        std::string resume;
        bool again = false;
        {
        Application app(width, height);
        if (!pbr) app.setPbrEnabled(false);
        if (shaders >= 0) app.setShadersEnabled(shaders == 1);
        if (timeOverride >= 0.0f) app.setTimeOverride(timeOverride);
        if (startupScreen) app.setStartupScreen(startupScreen);
        if (cinematicPath) app.setCinematic(cinematicPath);
        if (cinematicExport) app.setCinematicExport(cinematicExport);
        if (hasSeed) app.setSeedOverride(seed);
        if (buildTest) app.setBuildTest();
        if (mobTest) app.setMobTest();
        if (!mobSheetDir.empty()) app.setMobSheet(mobSheetDir);
        if (farmTest) app.setFarmTest();
        if (shopTest) app.setShopTest();
    if (swimTest) app.setSwimTest();
    if (startAt) app.setStartAt(startAt);
        if (panorama)
        {
            unsigned int panoramaSeed = 0;
            float px = 0.0f, py = 0.0f, pz = 0.0f;
            if (std::sscanf(panorama, "%u,%f,%f,%f", &panoramaSeed, &px, &py, &pz) == 4)
                app.setPanoramaOverride(panoramaSeed, px, py, pz);
        }
        if (dimensionName)
        {
            if (std::strcmp(dimensionName, "nether") == 0)
                app.setStartupDimension(Dimension::Nether);
            else if (std::strcmp(dimensionName, "end") == 0)
                app.setStartupDimension(Dimension::End);
        }
        if (hostOnStart) app.setHostOnStart();
        else if (joinAddress) app.setJoinOnStart(joinAddress);
        if (autoShotDelay > 0.0f) app.setAutoScreenshot(autoShotDelay);
        if (lanTest)
        {
            app.setLanTest(lanTest);
            if (autoShotDelay <= 0.0f) app.setAutoScreenshot(100000.0f);
        }
        app.run();
        again = app.reloadRequested();
        resume = app.reloadWorld();
        }
        while (again)
        {
            Packs::activateFromOptions("world");
            BiomeColours::reload();
            Application app(width, height);
            if (!pbr) app.setPbrEnabled(false);
            if (resume.empty()) app.setStartupScreen("settings");
            else app.setResumeWorld(resume);
            if (autoShotDelay > 0.0f) app.setAutoScreenshot(autoShotDelay);
            app.run();
            again = app.reloadRequested();
            resume = app.reloadWorld();
        }
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "Fatal error: %s\n", e.what());
        return 1;
    }

    return 0;
}
