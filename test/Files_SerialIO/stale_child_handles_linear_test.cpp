/* Copyright 2026 Franz Poeschel
 *
 * This file is part of openPMD-api.
 *
 * openPMD-api is free software: you can redistribute it and/or modify
 * it under the terms of of either the GNU General Public License or
 * the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * openPMD-api is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with openPMD-api. If not, see <http://www.gnu.org/licenses/>.
 */
#include "SerialIOTests.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

namespace stale_child_handles_linear
{
using namespace openPMD;

auto test(std::string const &ext) -> void
{
    std::string name = "../samples/stale_child_handles_%T." + ext;
    constexpr size_t nIterations = 3;
    std::vector<int> data{1, 2, 3, 4};

    {
        Series write(name, Access::CREATE);
        for (size_t i = 0; i < nIterations; ++i)
        {
            auto iteration = write.iterations[i];
            auto E_x = iteration.meshes["E"]["x"];
            E_x.resetDataset({Datatype::INT, {4}});
            E_x.storeChunk(data, {0}, {4});
            iteration.close();
        }
    }

    {
        /*
         * Retain handles to the Iteration and its descendants across the
         * advance. Advancing erases the Iteration, so the handles become stale
         * and any operation that has to walk the hierarchy must fail cleanly
         * instead of dereferencing the detached parent chain.
         */
        Series read(name, Access::READ_LINEAR);
        std::vector<Iteration> heldIterations;
        std::vector<Mesh> heldMeshes;
        std::vector<RecordComponent> heldComponents;
        for (auto &[index, iteration] : read.snapshots())
        {
            (void)index;
            heldIterations.push_back(iteration);
            heldMeshes.push_back(iteration.meshes.at("E"));
            heldComponents.push_back(iteration.meshes.at("E").at("x"));
        }
        REQUIRE(read.iterations.empty());
        for (auto &iteration : heldIterations)
        {
            REQUIRE_FALSE(iteration.valid());
            REQUIRE_THROWS_AS(iteration.open(), error::WrongAPIUsage);
            REQUIRE_THROWS_AS(iteration.close(), error::WrongAPIUsage);
        }
        for (auto &mesh : heldMeshes)
        {
            REQUIRE_THROWS_AS(mesh.seriesFlush(), error::WrongAPIUsage);
        }
        for (auto &component : heldComponents)
        {
            REQUIRE_THROWS_AS(component.seriesFlush(), error::WrongAPIUsage);
#if openPMD_USE_INVASIVE_TESTS
            REQUIRE_THROWS_AS(
                component.loadChunk<int>({0}, {4}), error::WrongAPIUsage);
#endif
        }
    }

    {
        /*
         * Same, but without keeping the Iteration handles alive. The
         * intermediate hierarchy nodes are already gone, so only the child
         * handles survive. This used to dereference a destroyed parent.
         */
        Series read(name, Access::READ_LINEAR);
        std::vector<RecordComponent> heldComponents;
        for (auto &[index, iteration] : read.snapshots())
        {
            (void)index;
            heldComponents.push_back(iteration.meshes.at("E").at("x"));
        }
        REQUIRE(read.iterations.empty());
        for (auto &component : heldComponents)
        {
            REQUIRE_THROWS_AS(component.seriesFlush(), error::WrongAPIUsage);
#if openPMD_USE_INVASIVE_TESTS
            REQUIRE_THROWS_AS(
                component.loadChunk<int>({0}, {4}), error::WrongAPIUsage);
#endif
        }
    }
}

} // namespace stale_child_handles_linear
