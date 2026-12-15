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
#include "openPMD/IO/ADIOS/macros.hpp"
#include "openPMD/auxiliary/Filesystem.hpp"
#include "openPMD/openPMD.hpp"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <vector>

#if openPMD_HAVE_ADIOS2 && openPMD_HAVE_ADIOS2_BP5

namespace
{
using namespace openPMD;

void clean(std::string const &file)
{
    auxiliary::remove_directory(file);
    auxiliary::remove_file(file);
}

std::string write_config(std::string const &extraAdios2Config = "")
{
    return R"({
        "many_iterations": true,
        "iteration_encoding": "variable_based",
        "adios2": {
            "engine": {"type": "bp5"})" +
        (extraAdios2Config.empty() ? "" : ", " + extraAdios2Config) + R"(
        }
    })";
}

bool has_group_table(std::string const &file)
{
    adios2::ADIOS adios;
    auto IO = adios.DeclareIO("inspect_group_table");
    IO.SetEngine("bp5");
    auto engine = IO.Open(file, adios2::Mode::Read);
    if (engine.BeginStep() != adios2::StepStatus::OK)
    {
        throw std::runtime_error("Could not open first step of " + file);
    }
    auto attributes = IO.AvailableAttributes();
    bool found = false;
    for (auto const &[name, _] : attributes)
    {
        if (name.rfind("__openPMD_groups", 0) == 0)
        {
            found = true;
            break;
        }
    }
    engine.EndStep();
    engine.Close();
    return found;
}

void write_iteration(Iteration iteration, int value)
{
    auto E_x = iteration.meshes["E"]["x"];
    E_x.resetDataset({Datatype::INT, {4}});
    std::vector<int> data(4, value);
    E_x.storeChunk(data, {0}, {4});
    iteration.setTime(static_cast<double>(value));
    iteration.setDt(static_cast<double>(value) + 1.0);
    iteration.close();
}

void read_and_verify(std::string const &file, size_t expectedIterations)
{
    Series read(file, Access::READ_LINEAR, write_config());
    size_t count = 0;
    for (auto &[index, iteration] : read.snapshots())
    {
        auto chunk = iteration.meshes["E"]["x"].loadChunk<int>({0}, {4});
        iteration.close();
        auto data = chunk.get();
        for (size_t i = 0; i < 4; ++i)
        {
            REQUIRE(data[i] == static_cast<int>(index));
        }
        ++count;
    }
    REQUIRE(count == expectedIterations);
}

TEST_CASE("adios2_many_iterations_group_table_default", "[serial][adios2]")
{
    std::string const file =
        "../samples/adios2_many_iterations_group_table/bp5_default.bp";
    clean(file);

    {
        Series write(file, Access::CREATE_LINEAR, write_config());
        auto iterations = write.snapshots();
        write_iteration(iterations[0], 0);
        write_iteration(iterations[1], 1);
    }

    REQUIRE_FALSE(has_group_table(file));
    read_and_verify(file, 2);
}

TEST_CASE("adios2_many_iterations_group_table_override", "[serial][adios2]")
{
    std::string const file =
        "../samples/adios2_many_iterations_group_table/bp5_override.bp";
    clean(file);

    {
        Series write(
            file,
            Access::CREATE_LINEAR,
            write_config(R"("use_group_table": true)"));
        auto iterations = write.snapshots();
        write_iteration(iterations[0], 0);
        write_iteration(iterations[1], 1);
    }

    REQUIRE(has_group_table(file));
    read_and_verify(file, 2);
}

TEST_CASE("adios2_many_iterations_group_based", "[serial][adios2]")
{
    std::string const file =
        "../samples/adios2_many_iterations_group_table/bp5_group_based.bp";
    clean(file);

    {
        Series write(
            file,
            Access::CREATE_LINEAR,
            R"({
                "many_iterations": true,
                "iteration_encoding": "group_based",
                "adios2": {"engine": {"type": "bp5"}}
            })");
        auto iterations = write.snapshots();
        write_iteration(iterations[0], 0);
        write_iteration(iterations[1], 1);
    }

    REQUIRE(has_group_table(file));
}

TEST_CASE("adios2_many_iterations_append", "[serial][adios2]")
{
    std::string const file =
        "../samples/adios2_many_iterations_group_table/bp5_append.bp";
    clean(file);

    {
        Series write(file, Access::CREATE_LINEAR, write_config());
        auto iterations = write.snapshots();
        write_iteration(iterations[0], 0);
        write_iteration(iterations[1], 1);
    }
    {
        Series write(file, Access::APPEND_LINEAR, write_config());
        auto iterations = write.snapshots();
        write_iteration(iterations[2], 2);
    }

    REQUIRE_FALSE(has_group_table(file));
    read_and_verify(file, 3);
}
} // namespace

#endif
