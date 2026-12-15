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
 * Opening a single iteration file of a file-based Series is a valid workflow.
 * In that case the file system scan in Series::readFileBased is skipped and
 * the Iterations are materialized by readGorVBased() instead, so the lazy
 * discovery bookkeeping (SeriesData::m_iterationFilenames) stays empty.
 * Reading the file in READ_LINEAR must still yield the Iteration.
 */
void single_file_linear(std::string const &ext)
{
    std::string const name = "../samples/single_file_linear_%T." + ext;
    std::vector<int> data{1, 2, 3, 4};
    constexpr std::size_t nIterations = 3;
    {
        Series write(name, Access::CREATE);
        for (std::size_t i = 0; i < nIterations; ++i)
        {
            Iteration iteration = write.iterations[i];
            auto E_x = iteration.meshes["E"]["x"];
            E_x.resetDataset({Datatype::INT, {4}});
            E_x.storeChunk(data, {0}, {4});
            iteration.close();
        }
    }

    /*
     * Open one concrete Iteration file in linear read mode. This must find
     * Iteration 1 (and only Iteration 1), even though the file-based Series
     * was not discovered through a directory scan.
     */
    std::string const single = "../samples/single_file_linear_1." + ext;
    Series read(single, Access::READ_LINEAR);
    std::vector<Iteration::IterationIndex_t> seen;
    for (auto &[index, iteration] : read.snapshots())
    {
        seen.push_back(index);
        auto chunk = iteration.meshes["E"]["x"].loadChunk<int>({0}, {4});
        iteration.close();
        auto array = chunk.get();
        for (std::size_t i = 0; i < data.size(); ++i)
        {
            REQUIRE(array[i] == data[i]);
        }
    }
    REQUIRE(seen == std::vector<Iteration::IterationIndex_t>{1});
}

TEST_CASE("single_file_linear", "[serial]")
{
    for (auto const &ext : getFileExtensions())
    {
        if (ext == "sst" || ext == "ssc" || ext == "bp5" || ext == "toml")
        {
            continue;
        }
        single_file_linear(ext);
    }
}
} // namespace
