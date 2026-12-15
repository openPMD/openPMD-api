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
#include <openPMD/openPMD.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

namespace
{
using namespace openPMD;

/*
 * `many_iterations` is documented to support strictly increasing Iteration
 * indices and visiting each Iteration at most once. Forward random access is
 * strictly increasing and is allowed by the write path, so it must also work
 * for reads.
 *
 * This test currently fails: StatefulSnapshotsContainer::at() rejects every
 * key that is not the currently active Iteration, including forward jumps.
 */
void many_iterations_forward_access(std::string const &ext)
{
    std::string const name =
        "../samples/many_iterations_forward_access_%T." + ext;
    std::string const config = R"({"many_iterations": true})";
    std::vector<Iteration::IterationIndex_t> const indices{0, 3, 7};

    {
        Series write(name, Access::CREATE_LINEAR, config);
        auto iterations = write.snapshots();
        for (auto index : indices)
        {
            Iteration iteration = iterations[index];
            std::vector<int> data(4, static_cast<int>(index));
            auto E_x = iteration.meshes["E"]["x"];
            E_x.resetDataset({Datatype::INT, {4}});
            E_x.storeChunk(data, {0}, {4});
            iteration.close();
        }
    }

    {
        Series read(name, Access::READ_LINEAR, config);
        Iteration iteration = read.snapshots()[indices.back()];
        auto chunk = iteration.meshes["E"]["x"].loadChunk<int>({0}, {4});
        iteration.close();
        auto array = chunk.get();
        for (std::size_t i = 0; i < 4; ++i)
        {
            REQUIRE(array[i] == static_cast<int>(indices.back()));
        }
    }
}

TEST_CASE("many_iterations_forward_access", "[serial]")
{
    for (auto const &ext : getFileExtensions())
    {
        if (ext == "sst" || ext == "ssc" || ext == "bp5" || ext == "toml")
        {
            continue;
        }
        many_iterations_forward_access(ext);
    }
}
} // namespace
