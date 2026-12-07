/* Copyright 2017-2025 Fabian Koller, Axel Huebl, Franz Poeschel, Luca Fedeli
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
 * GNU General Public License and the GNU Lesser General Public License
 * for more details.
 *
 * You should have received a copy of the GNU General Public License
 * and the GNU Lesser General Public License along with openPMD-api.
 * If not, see <http://www.gnu.org/licenses/>.
 */
#pragma once

#include "openPMD/Error.hpp"
#include "openPMD/IO/AbstractIOHandler.hpp"
#include "openPMD/IO/Access.hpp"
#include "openPMD/IO/Format.hpp"
#include "openPMD/Iteration.hpp"
#include "openPMD/IterationEncoding.hpp"
#include "openPMD/Streaming.hpp"
#include "openPMD/auxiliary/TypeTraits.hpp"
#include "openPMD/auxiliary/Variant.hpp"
#include "openPMD/backend/Attributable.hpp"
#include "openPMD/backend/Container.hpp"
#include "openPMD/backend/HierarchyVisitor.hpp"
#include "openPMD/backend/ParsePreference.hpp"
#include "openPMD/backend/PerIterationData.hpp"
#include "openPMD/config.hpp"
#include "openPMD/snapshots/Snapshots.hpp"
#include "openPMD/version.hpp"

#if openPMD_HAVE_MPI
#include <mpi.h>
#endif

#include <cstdint> // uint64_t
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

// expose private and protected members for invasive testing
#ifndef OPENPMD_private
#define OPENPMD_private private:
#endif

namespace openPMD
{
class ReadIterations;
class StatefulIterator;
class Series;

namespace internal
{
    /* Just a more self-documenting boolean used for
     * m_iterationEncodingSetExplicitly */
    enum class default_or_explicit : bool
    {
        default_,
        explicit_
    };
    /**
     * @brief Data members for Series. Pinned at one memory location.
     *
     * (Not movable or copyable)
     *
     * Class is final since our std::shared_ptr<Data_t> pattern has the little
     * disadvantage that child constructors overwrite the parent constructors.
     * Since the SeriesData constructor does some initialization, making this
     * class final avoids stumbling over this pitfall.
     *
     */
    class SeriesData final : public AttributableData
    {
    public:
        explicit SeriesData() = default;

        SeriesData(SeriesData const &) = delete;
        SeriesData(SeriesData &&) = delete;

        SeriesData &operator=(SeriesData const &) = delete;
        SeriesData &operator=(SeriesData &&) = delete;

        using IterationIndex_t = Iteration::IterationIndex_t;
        using IterationsContainer_t = Iterations;
        Iterations iterations{};

        /**
         * Series::readIterations() returns an iterator type that modifies the
         * state of the Series (by proceeding through IO steps).
         * Hence, we need to make sure that there is only one of them, otherwise
         * they will both make modifications to the Series that the other
         * iterator is not aware of.
         *
         * Plan: At some point, we should add a second iterator type that does
         * not change the state. Series::readIterations() should then return
         * either this or that iterator depending on read mode (linear or
         * random-access) and backend capabilities.
         *
         * Due to include order, this member needs to be a pointer instead of
         * an optional.
         */
        std::unique_ptr<StatefulIterator> m_sharedStatefulIterator;
        /**
         * For writing: Remember which iterations have been written in the
         * currently active output step. Use this later when writing the
         * snapshot attribute.
         */
        std::set<IterationIndex_t> m_currentlyActiveIterations;
        /**
         * For reading: In which IO step do I need to look for an Iteration?
         */
        std::unordered_map<IterationIndex_t, size_t> m_snapshotToStep;
        /**
         * This map contains the filenames of those Iterations which were found
         * on the file system upon opening the Series for reading in file-based
         * encoding. It is only written to by readFileBased().
         * Other files that we create anew have names generated live by
         * iterationFilename(), but files that existed previously might have
         * different padding.
         * This information is required for re-opening Iterations after closing.
         * Since ADIOS2 has no read-write mode, this is important in our own
         * READ_WRITE mode when re-opening a closed file in file-based encoding:
         * A file that existed previously is re-opened in Read mode and will
         * not support updating its contents.
         * (Note that this is NOT a restriction of re-opening, this is
         * fundamentally a restriction of R/W in ADIOS2. Files can be
         * written XOR read.)
         * A file that we created anew is re-opened in Append mode to continue
         * writing data to it. Using `adios2.engine.parameters.FlattenSteps =
         * "ON"` is recommended in this case.
         */
        std::unordered_map<IterationIndex_t, std::string> m_iterationFilenames;

        /**
         * In linear read mode with file-based iteration encoding, the file
         * system is scanned once and only the Iteration indices are remembered
         * here. Iteration objects are materialized lazily when the iterator
         * visits them, so that a Series with millions of Iterations does not
         * create millions of frontend objects up front.
         *
         * Sorted in ascending order. Empty in non-lazy / non-file-based modes.
         */
        std::vector<IterationIndex_t> m_fileBasedIterationOrder;
        /**
         * Needed if reading a single iteration of a file-based series.
         * Users may specify the concrete filename of one iteration instead of
         * the file-based expansion pattern. In that case, the filename must not
         * be constructed from prefix, infix and suffix as usual in file-based
         * iteration encoding. Instead, the user-specified filename should be
         * used directly. Store that filename in the following Option to
         * indicate this situation.
         */
        std::optional<std::string> m_overrideFilebasedFilename;
        /**
         * Name of the iteration without filename suffix.
         * In case of file-based iteration encoding, with expansion pattern.
         * E.g.: simData.bp      -> simData
         *       simData_%06T.h5 -> simData_%06T
         */
        std::string m_name;
        /**
         * Filename leading up to the expansion pattern.
         * Only used for file-based iteration encoding.
         */
        std::string m_filenamePrefix;
        /**
         * Filename after the expansion pattern without filename extension.
         */
        std::string m_filenamePostfix;
        /**
         * Filename extension as specified by the user.
         * (Not necessarily the backend's default suffix)
         */
        std::string m_filenameExtension;
        /**
         * The padding in file-based iteration encoding.
         * 0 if no padding is given (%T pattern).
         * -1 if no expansion pattern has been parsed.
         */
        int m_filenamePadding = -1;
        /**
         * The iteration encoding used in this series.
         */
        IterationEncoding m_iterationEncoding{};
        /*
         * ADIOS2 should use variable-based encoding as default rather than
         * group-based encoding as much as possible.
         * Since this cannot be decided at construction time, groupBased
         * encoding is selected first, and re-decided later.
         * However, when group-based encoding is selected by the user explcitly,
         * that selection should not be changed again.
         * Hence, remember that here.
         */
        default_or_explicit m_iterationEncodingSetExplicitly =
            default_or_explicit::default_;
        /**
         * Detected IO format (backend).
         */
        Format m_format;

        /*
         * This stores data items that are:
         *
         * 1. global in group and variable encodings
         * 2. per-iteration in file encoding
         *
         * The struct is stored as part of the Series and as part of each
         * Iteration. Access must be distinguished by iteration encoding.
         */
        PerIterationData m_perIterationData;

        /**
         * True if a user opts into lazy parsing.
         */
        bool m_parseLazily = false;
        uint64_t m_hintLazyParsingAfterTimeout = 20; // seconds

        /**
         * Optimization flag for linear access modes (READ_LINEAR /
         * CREATE_LINEAR / APPEND_LINEAR) with very many, tiny Iterations.
         *
         * When enabled, features that require remembering Iterations that
         * have already been processed are disabled: Iterations may only be
         * visited in strictly increasing index order and each at most once,
         * closed Iterations may not be re-acquired, and the bookkeeping for
         * detecting duplicates/out-of-order Iterations is not kept.
         *
         * Configured via the backend-independent JSON/TOML key
         * `many_iterations` or the environment variable
         * `OPENPMD_MANY_ITERATIONS`.
         */
        bool m_manyIterations = false;

        /**
         * In variable-based encoding, all backends except ADIOS2 can only write
         * one single iteration. So, we remember if we already had a step,
         * and if yes, Parameter<Operation::ADVANCE>::isThisStepMandatory is
         * set as true in variable-based encoding.
         * The backend will then throw if it has no support for steps.
         */
        bool m_wroteAtLeastOneIOStep = false;

        /**
         * Remember the preference that the backend specified for parsing.
         * Not used in file-based iteration encoding, empty then.
         * In linear read mode, parsing only starts after calling
         * Series::readIterations(), empty before that point.
         */
        std::optional<ParsePreference> m_parsePreference;

        std::optional<std::function<AbstractIOHandler *(Series &)>>
            m_deferred_initialization = std::nullopt;

        void close();

#if openPMD_HAVE_MPI
        /*
         * @todo Once we have separate MPI headers, move this there.
         */
        std::optional<MPI_Comm> m_communicator;
#endif

        struct NoSourceSpecified
        {};
        struct SourceSpecifiedViaJSON
        {
            std::string value;
        };
        struct SourceSpecifiedManually
        {
            std::string value;
        };

        struct RankTableData
        {
            std::variant<
                NoSourceSpecified,
                SourceSpecifiedViaJSON,
                SourceSpecifiedManually>
                m_rankTableSource;
            std::optional<chunk_assignment::RankMeta> m_bufferedRead;
        };
        RankTableData m_rankTable;
    }; // SeriesData

    class SeriesInternal;
} // namespace internal

/** @brief  Implementation for the root level of the openPMD hierarchy.
 *
 * Entry point and common link between all iterations of particle and mesh data.
 *
 * @see
 * https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#hierarchy-of-the-data-file
 * @see
 * https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#iterations-and-time-series
 */
class Series : public Attributable
{
    friend class Attributable;
    friend class Iteration;
    friend class Writable;
    friend class ReadIterations;
    friend class StatefulIterator;
    friend class internal::SeriesData;
    friend class internal::AttributableData;
    friend class StatefulSnapshotsContainer;
    template <typename T, typename Series_type>
    friend T &internal::makeOwning(T &self, Series_type);

public:
    explicit Series();

#if openPMD_HAVE_MPI
    /**
     * @brief Construct a new Series
     *
     * For further details, refer to the documentation of the non-MPI overload.
     *
     * @param filepath The file path.
     * @param at Access mode.
     * @param comm The MPI communicator.
     * @param options Advanced backend configuration via JSON.
     *      May be specified as a JSON-formatted string directly, or as a path
     *      to a JSON textfile, prepended by an at sign '@'.
     */
    Series(
        std::string const &filepath,
        Access at,
        MPI_Comm comm,
        std::string const &options = "{}");
#endif

    /**
     * @brief Construct a new Series.
     *
     * For details on access modes, JSON/TOML configuration and iteration
     * encoding, refer to:
     *
     * * https://openpmd-api.readthedocs.io/en/latest/usage/workflow.html#access-modes
     * * https://openpmd-api.readthedocs.io/en/latest/details/backendconfig.html
     * * https://openpmd-api.readthedocs.io/en/latest/usage/concepts.html#iteration-and-series
     *
     * In case of file-based iteration encoding, the file names for each
     * iteration are determined by an expansion pattern that must be specified.
     * It takes one out of two possible forms:
     *
     * 1. Simple form: %T is replaced with the iteration index, e.g.
     *    `simData_%T.bp` becomes `simData_50.bp`.
     * 2. Padded form: e.g. %06T is replaced with the iteration index padded to
     *    at least six digits. `simData_%06T.bp` becomes `simData_000050.bp`.
     *
     * The backend is determined:
     *
     * 1. Explicitly via the JSON/TOML parameter `backend`, e.g. `{"backend":
     *    "adios2"}`.
     * 2. Otherwise implicitly from the filename extension, e.g.
     *    `simData_%T.h5`.
     *
     * The filename extension can be replaced with a globbing pattern %E.
     * It will be replaced with an automatically determined file name extension:
     *
     * 1. In CREATE mode: The extension is set to a backend-specific default
     *    extension. This requires that the backend is specified via JSON/TOML.
     * 2. In READ_ONLY, READ_WRITE and READ_LINEAR modes: These modes require
     *    that files already exist on disk. The disk will be scanned for files
     *    that match the pattern and the resulting file extension will be used.
     *    If the result is ambiguous or no such file is found, an error is
     *    raised.
     * 3. In APPEND mode: Like (2.), except if no matching file is found. In
     *    that case, the procedure of (1.) is used, owing to the fact that
     *    APPEND mode can be used to create new datasets.
     *
     * @param filepath The file path.
     * @param at Access mode.
     * @param options Advanced backend configuration via JSON.
     *      May be specified as a JSON/TOML-formatted string directly, or as a
     *      path to a JSON/TOML textfile, prepended by an at sign '@'.
     */
    Series(
        std::string const &filepath,
        Access at,
        std::string const &options = "{}");

    Series(Series const &) = default;
    Series(Series &&) = default;

    Series &operator=(Series const &) = default;
    Series &operator=(Series &&) = default;

    ~Series() override = default;

    /**
     * An unsigned integer type, used to identify Iterations in a Series.
     */
    using IterationIndex_t = Iteration::IterationIndex_t;
    /**
     * Type for a container of Iterations indexed by IterationIndex_t.
     */
    using IterationsContainer_t = internal::SeriesData::IterationsContainer_t;
    Iterations iterations;

    /**
     * @brief Is this a usable Series object?
     *
     * @return true If a Series has been opened for reading and/or writing.
     * @return false If the object has been default-constructed.
     */
    operator bool() const;

    /**
     * @return  String representing the current enforced version of the <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#hierarchy-of-the-data-file">openPMD
     * standard</A>.
     */
    std::string openPMD() const;
    /** Set the version of the enforced <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#hierarchy-of-the-data-file">openPMD
     * standard</A>.
     *
     * @param   openPMD   String <CODE>MAJOR.MINOR.REVISION</CODE> of the
     * desired version of the openPMD standard.
     * @return  Reference to modified series.
     */
    Series &setOpenPMD(std::string const &openPMD);

    /**
     * @return  32-bit mask of applied extensions to the <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#hierarchy-of-the-data-file">openPMD
     * standard</A>.
     */
    uint32_t openPMDextension() const;
    /** Set a 32-bit mask of applied extensions to the <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#hierarchy-of-the-data-file">openPMD
     * standard</A>.
     *
     * @param   openPMDextension  Unsigned 32-bit integer used as a bit-mask of
     * applied extensions.
     * @return  Reference to modified series.
     */
    Series &setOpenPMDextension(uint32_t openPMDextension);

    /**
     * @return  String representing the common prefix for all data sets and
     * sub-groups of a specific iteration.
     */
    std::string basePath() const;
    /** Set the common prefix for all data sets and sub-groups of a specific
     * iteration.
     *
     * @param   basePath    String of the common prefix for all data sets and
     * sub-groups of a specific iteration.
     * @return  Reference to modified series.
     */
    Series &setBasePath(std::string const &basePath);

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String representing the path to mesh records, relative(!) to
     * <CODE>basePath</CODE>.
     */
    std::string meshesPath() const;
    /** Set the path to <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#mesh-based-records">mesh
     * records</A>, relative(!) to <CODE>basePath</CODE>.
     *
     * @param   meshesPath  String of the path to <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#mesh-based-records">mesh
     * records</A>, relative(!) to <CODE>basePath</CODE>.
     * @return  Reference to modified series.
     */
    Series &setMeshesPath(std::string const &meshesPath);

    /**
     * @return True if there is a rankTable dataset defined for this Series.
     *         False in write-only access modes.
     *         Will indiscriminately return false in file encoding:
     *         rankTable is not explicitly supported in file encoding,
     *         finding out if one is defined would require opening all available
     *         files. You may still call Series::rankTable() to retrieve the
     *         rank table if you know that there is one, but note that it will
     *         return the rank table from the file that was last opened.
     */
    bool hasRankTableRead();

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @param collective Run this read operation collectively.
                There might be an enormous IO overhead if running this
                operation non-collectively.
                To make this explicit to users, there is no default parameter.
                Parameter is ignored if compiling without MPI support, (it is
                present for the sake of a consistent API).
     * @return  Vector with a String per (writing) MPI rank, indicating user-
     *          defined meta information per rank. Example: host name.
     */
#if openPMD_HAVE_MPI
    chunk_assignment::RankMeta rankTable(bool collective);
#else
    chunk_assignment::RankMeta rankTable(bool collective = false);
#endif

    /**
     * @brief Set the Mpi Ranks Meta Info attribute, i.e. a Vector with
     *        a String per (writing) MPI rank, indicating user-
     *        defined meta information per rank. Example: host name.
     *
     * @return Reference to modified series.
     */
    Series &setRankTable(std::string const &myRankInfo);

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String representing the path to particle species, relative(!) to
     * <CODE>basePath</CODE>.
     */
    std::string particlesPath() const;
    /** Set the path to groups for each <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#particle-records">particle
     * species</A>, relative(!) to <CODE>basePath</CODE>.
     *
     * @param   particlesPath   String of the path to groups for each <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#particle-records">particle
     * species</A>, relative(!) to <CODE>basePath</CODE>.
     * @return  Reference to modified series.
     */
    Series &setParticlesPath(std::string const &particlesPath);

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String indicating author and contact for the information in the
     * file.
     */
    std::string author() const;
    /** Indicate the author and contact for the information in the file.
     *
     * @param   author  String indicating author and contact for the information
     * in the file.
     * @return  Reference to modified series.
     */
    Series &setAuthor(std::string const &author);

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String indicating the software/code/simulation that created the
     * file;
     */
    std::string software() const;
    /** Indicate the software/code/simulation that created the file.
     *
     * @param   newName    String indicating the software/code/simulation that
     * created the file.
     * @param   newVersion String indicating the version of the
     * software/code/simulation that created the file.
     * @return  Reference to modified series.
     */
    Series &setSoftware(
        std::string const &newName,
        std::string const &newVersion = std::string("unspecified"));

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String indicating the version of the software/code/simulation
     * that created the file.
     */
    std::string softwareVersion() const;
    /** Indicate the version of the software/code/simulation that created the
     * file.
     *
     * @deprecated Set the version with the second argument of setSoftware()
     *
     * @param   softwareVersion String indicating the version of the
     * software/code/simulation that created the file.
     * @return  Reference to modified series.
     */
    [[deprecated(
        "Set the version with the second argument of setSoftware()")]] Series &
    setSoftwareVersion(std::string const &softwareVersion);

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String indicating date of creation.
     */
    std::string date() const;
    /** Indicate the date of creation.
     *
     * @param   date    String indicating the date of creation.
     * @return  Reference to modified series.
     */
    Series &setDate(std::string const &date);

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String indicating dependencies of software that were used to
     * create the file.
     */
    std::string softwareDependencies() const;
    /** Indicate dependencies of software that were used to create the file.
     *
     * @param   newSoftwareDependencies String indicating dependencies of
     * software that were used to create the file (semicolon-separated list if
     * needed).
     * @return  Reference to modified series.
     */
    Series &setSoftwareDependencies(std::string const &newSoftwareDependencies);

    /**
     * @throw   no_such_attribute_error If optional attribute is not present.
     * @return  String indicating the machine or relevant hardware that created
     * the file.
     */
    std::string machine() const;
    /** Indicate the machine or relevant hardware that created the file.
     *
     * @param   newMachine String indicating the machine or relevant hardware
     * that created the file (semicolon-separated list if needed)..
     * @return  Reference to modified series.
     */
    Series &setMachine(std::string const &newMachine);

    /**
     * @return  Current encoding style for multiple iterations in this series.
     */
    IterationEncoding iterationEncoding() const;
    /** Set the <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#iterations-and-time-series">encoding
     * style</A> for multiple iterations in this series. A preview on the <A
     * HREF="https://github.com/openPMD/openPMD-standard/pull/250">openPMD 2.0
     * variable-based iteration encoding</A> can be activated with this call.
     * Making full use of the variable-based iteration encoding requires (1)
     * explicit support by the backend (available only in ADIOS2) and (2) use of
     * the openPMD streaming API. In other backends and without the streaming
     * API, only one iteration/snapshot may be written in the variable-based
     * encoding, making this encoding a good choice for single-snapshot data
     * dumps.
     *
     * @param   iterationEncoding   Desired <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#iterations-and-time-series">encoding
     * style</A> for multiple iterations in this series.
     * @return  Reference to modified series.
     */
    Series &setIterationEncoding(IterationEncoding iterationEncoding);

    /**
     * @return  String describing a <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#iterations-and-time-series">pattern</A>
     * describing how to access single iterations in the raw file.
     */
    std::string iterationFormat() const;
    /** Set a <A
     * HREF="https://github.com/openPMD/openPMD-standard/blob/latest/STANDARD.md#iterations-and-time-series">pattern</A>
     * describing how to access single iterations in the raw file.
     *
     * @param   iterationFormat String with the iteration regex <CODE>\%T</CODE>
     * defining either the series of files (fileBased) or the series of groups
     * within a single file (groupBased) that allows to extract the iteration
     * from it. For fileBased formats the iteration must be included in the file
     * name. The format depends on the selected iterationEncoding method.
     * @return  Reference to modified series.
     */
    Series &setIterationFormat(std::string const &iterationFormat);

    /**
     * @return String of a pattern for file names.
     */
    std::string name() const;

    /** Set the pattern for file names.
     *
     * @param   name    String of the pattern for file names. Must include
     * iteration regex <CODE>\%T</CODE> for fileBased data.
     * @return  Reference to modified series.
     */
    Series &setName(std::string const &name);

    /** The currently used backend
     *
     * @see AbstractIOHandler::backendName()
     *
     * @return String of a pattern for data backend.
     */
    std::string backend() const;
    std::string backend();

    /** Execute all required remaining IO operations to write or read data.
     *
     * @param backendConfig Further backend-specific instructions on how to
     *                      implement this flush call.
     *                      Must be provided in-line, configuration is not read
     *                      from files.
     */
    void flush(std::string backendConfig = "{}");

    /**
     * @brief Entry point to the reading end of the streaming API.
     *
     * Creates and returns an instance of the ReadIterations class which can
     * be used for iterating over the openPMD iterations in a C++11-style for
     * loop.
     * `Series::readIterations()` is an intentionally restricted API that
     * ensures a workflow which also works in streaming setups, e.g. an
     * iteration cannot be opened again once it has been closed.
     * For a less restrictive API in non-streaming situations,
     * `Series::iterations` can be accessed directly.
     * Look for the ReadIterations class for further documentation.
     *
     * @return ReadIterations
     */
    ReadIterations readIterations();

    /** @brief Preferred way to access Iterations/Snapshots. Single API for all
     *         workflows and access modi.
     *
     * Two fundamental workflows for Iteration/Snapshot processing exist:
     *
     * 1. Random-access workflow: Iterations/Snapshots are accessed
     *    independently from one another. Users must take care to open()
     *    and close() them as needed.
     *    More than one Iteration can be open at the same time.
     * 2. Linear/Synchronous workflow:
     *    The (parallel) Series has one shared state. The effect is twofold:
     *      (a) Advancing one iterator, e.g. via `operator++()` will advance all
     *          other iterators as well.
     *      (b) Advancing an iterator is collective, all MPI ranks must
                participate.
     *    The workflow is generally managed more automatically,
     *    `Iteration::open()` is not needed, `Iteration::close()` is
     *    recommended, but not needed. In READ_LINEAR mode, parsed Iteration
     *    data is deleted upon closing (and will be reparsed upon reopening)
     *    for a better support of datasets with many Snapshots/Iterations. This
     *    happens only if user code explicitly calls Iteration::close().
     *    This mode generally brings better performance than random access mode
     *    due to the more restricted workflow.
     *    For accessing some kinds of Series, Synchronous access is even
     *    necessary, e.g. for Streaming workflows or variable-based encoding.
     *    (In future, random-access of Series with variable-based encoding will
     *    be possible under the condition that each Iteration/Snapshot has the
     *    same internal structure).
     *
     * As a rule of thumb, the synchronous workflow should be preferred as long
     * as possible. The random-access workflow should be chosen when more
     * flexible interaction with Snapshots is needed (especially for
     * random-access read patterns).
     *
     * Random-vs.-Synchronous access is determined by the chosen Access modes:
     * Access modes suffixed with _LINEAR will select the linear workflow, those
     * suffixed with _RANDOM_ACCESS will select the random-access workflows.
     * READ_WRITE selects the RANDOM_ACCESS workflow.
     * Legacy access names (CREATE, APPEND, READ_ONLY) map to their
     * RANDOM_ACCESS counterparts.
     *
     */
    Snapshots snapshots();

    /**
     * @brief Parse the Series.
     *
     * Only necessary in linear read mode.
     * In linear read mode, the Series constructor does not do any IO accesses.
     * This call effectively triggers the side effects of
     * Series::readIterations(), for use cases where data needs to be accessed
     * before iterating through the iterations.
     *
     * The reason for introducing this restricted alias to
     * Series::readIterations() is that the name "readIterations" is misleading
     * for that use case: When using IO steps, this call only ensures that the
     * first step is parsed.
     */
    void parseBase();

    /**
     * @brief Entry point to the writing end of the streaming API.
     *
     * Shorthand for `Series::snapshots()` for access types CREATE and APPEND
     * called with parameter SnapshotWorkflow::Synchronous, i.e. for
     * streaming-aware data producers.
     *
     * @return WriteIterations
     */
    WriteIterations writeIterations();

    /**
     * @brief Close the Series and release the data storage/transport backends.
     *
     * This is an explicit API call for what the Series::~Series() destructor
     * would do otherwise.
     * All backends are closed after calling this method.
     * The Series should be treated as destroyed after calling this method.
     * The Series will be evaluated as false in boolean contexts after calling
     * this method.
     */
    void close();

    [[nodiscard]] bool closed() const;

    void visitHierarchy(HierarchyVisitor &v, bool recursive) override;

    /**
     * This overrides Attributable::iterationFlush() which will fail on Series.
     */
    template <typename X = void, typename... Args>
    auto iterationFlush(Args &&...)
    {
        static_assert(
            auxiliary::dependent_false_v<X>,
            "Cannot call this on an instance of Series.");
    }

    // clang-format off
OPENPMD_private
    // clang-format on

    static constexpr char const *const BASEPATH = "/data/%T/";

    struct ParsedInput;
    using iterations_t = decltype(internal::SeriesData::iterations);
    using iterations_iterator = iterations_t::iterator;

    using Data_t = internal::SeriesData;
    struct destroy_wrapper
    {
        ~destroy_wrapper();

        std::shared_ptr<Data_t> m_seriesDirect = nullptr;
        template <typename... Args>
        destroy_wrapper([[maybe_unused]] int constructor_tag, Args &&...args)
            : m_seriesDirect(std::forward<Args>(args)...)
        {}
    };
    std::shared_ptr<destroy_wrapper> m_seriesIndirect;

    inline std::shared_ptr<Data_t> getShared()
    {
        return m_seriesIndirect->m_seriesDirect;
    }

    inline Data_t &get()
    {
        if (m_seriesIndirect)
        {
            return *m_seriesIndirect->m_seriesDirect;
        }
        else
        {
            throw std::runtime_error(
                "[Series] Cannot use default-constructed Series.");
        }
    }

    inline Data_t const &get() const
    {
        if (m_seriesIndirect)
        {
            return *m_seriesIndirect->m_seriesDirect;
        }
        else
        {
            throw std::runtime_error(
                "[Series] Cannot use default-constructed Series.");
        }
    }

    inline void setData(std::shared_ptr<internal::SeriesData> series)
    {
        if (m_seriesIndirect)
        {
            m_seriesIndirect->m_seriesDirect = std::move(series);
        }
        else
        {
            m_seriesIndirect =
                std::make_shared<destroy_wrapper>(0, std::move(series));
        }
        iterations = m_seriesIndirect->m_seriesDirect->iterations;
        Attributable::setData(m_seriesIndirect->m_seriesDirect);
    }

    std::unique_ptr<ParsedInput> parseInput(std::string);
    /**
     * @brief Parse non-backend-specific configuration in JSON config.
     *
     * Currently this parses the keys defer_iteration_parsing, backend and
     * iteration_encoding.
     *
     * @tparam TracingJSON template parameter so we don't have
     *         to include the JSON lib here
     */
    template <typename TracingJSON>
    void parseJsonOptions(TracingJSON &options, ParsedInput &);
    bool hasExpansionPattern(std::string filenameWithExtension);
    bool reparseExpansionPattern(std::string filenameWithExtension);
    template <typename... MPI_Communicator>
    void init(
        std::string const &filepath,
        Access at,
        std::string const &options,
        MPI_Communicator &&...);
    template <typename TracingJSON, typename... MPI_Communicator>
    std::tuple<std::unique_ptr<ParsedInput>, TracingJSON> initIOHandler(
        std::string const &filepath,
        std::string const &options,
        Access at,
        bool resolve_generic_extension,
        MPI_Communicator &&...);
    void initSeries(
        std::unique_ptr<AbstractIOHandler>, std::unique_ptr<ParsedInput>);
    void initDefaults(IterationEncoding, bool initAll = false);
    /**
     * @brief Internal call for flushing a Series.
     *
     * Any flushing of the Series will pass through this call.
     *
     * @param begin Start of the range of iterations to flush.
     * @param end End of the range of iterations to flush.
     * @param flushParams Flush params, as documented in AbstractIOHandler.hpp.
     * @param flushIOHandler Tasks will always be enqueued to the backend.
     *     If this flag is true, tasks will be flushed to the backend.
     */
    std::future<void> flush_impl(
        iterations_iterator begin,
        iterations_iterator end,
        internal::FlushParams const &flushParams,
        bool flushIOHandler = true);
    void flushFileBased(
        iterations_iterator begin,
        iterations_iterator end,
        internal::FlushParams const &flushParams,
        bool flushIOHandler = true);
    /*
     * Group-based and variable-based iteration layouts share a lot of logic
     * (realistically, the variable-based iteration layout only throws out
     *  one layer in the hierarchy).
     * As a convention, methods that deal with both layouts are called
     * .*GorVBased, short for .*GroupOrVariableBased
     */
    void flushGorVBased(
        iterations_iterator begin,
        iterations_iterator end,
        internal::FlushParams const &flushParams,
        bool flushIOHandler = true);
    void flushRankTable(FlushLevel, Attributable &attributable);
    /* Parameter `read_only_this_single_iteration` used for reopening an
     * Iteration after closing it.
     */
    void readFileBased(
        std::optional<IterationIndex_t> read_only_this_single_iteration);
    void readOneIterationFileBased(std::string const &filePath);
    /**
     * Note on re-parsing of a Series:
     * If init == false, the parsing process will seek for new
     * Iterations/Records/Record Components etc.
     * If series.iterations contains the attribute `snapshot`, returns its
     * value.
     * If do_always_throw_errors is false, this method will try to handle errors
     * and turn them into a warning (useful when parsing a Series, since parsing
     * should succeed without issue).
     * If true, the error will always be re-thrown (useful when using
     * ReadIterations since those methods should be aware when the current step
     * is broken).
     * Parameter `read_only_this_single_iteration` used for reopening an
     * Iteration after closing it.
     */
    std::vector<IterationIndex_t> readGorVBased(
        bool do_always_throw_errors,
        bool init,
        std::optional<IterationIndex_t> read_only_this_single_iteration);
    void readBase();
    std::string iterationFilename(IterationIndex_t i);

    enum class IterationOpened : bool
    {
        HasBeenOpened,
        RemainsClosed
    };
    /*
     * For use by flushFileBased, flushGorVBased
     * Open an iteration, but only if necessary.
     * Only open if the iteration is dirty and if it is not in deferred
     * parse state.
     */
    IterationOpened
    openIterationIfDirty(IterationIndex_t index, Iteration &iteration);
    /*
     * Open an iteration. Ensures that the iteration's m_closed status
     * is set properly and that any files pertaining to the iteration
     * is opened.
     * Does not create files when called in CREATE mode.
     */
    void openIteration(IterationIndex_t index, Iteration &iteration);

    /**
     * Find the given iteration in Series::iterations and return an iterator
     * into Series::iterations at that place.
     */
    iterations_iterator indexOf(Iteration const &);

    /**
     * Erase the given (closed) Iteration from Series::iterations in order to
     * reclaim memory in linear workflows.
     *
     * The Iteration is *not* deleted from the backend (no DELETE_PATH is
     * issued). Handles that still refer to it, as well as handles to any of its
     * descendants, are invalidated: the Iteration's weak parent link is
     * severed, so operations that need to navigate the hierarchy throw
     * error::WrongAPIUsage instead of dereferencing a detached parent. The
     * deferred DEREGISTER task enqueued when the Writable is destroyed carries
     * the Writable's stable id, so reuse of its memory address cannot confuse
     * it.
     *
     * @return iterator following the erased element.
     */
    iterations_iterator eraseIteration(iterations_iterator it);

    /**
     * @brief In step-based IO mode, begin or end an IO step for the given
     *        iteration.
     *
     * Called internally by Iteration::beginStep and Iteration::endStep.
     *
     * @param mode Whether to begin or end a step.
     * @param file The Attributable representing the iteration. In file-based
     *             iteration layout, this is an Iteration object, in group-
     *             based layout, it's the Series object.
     * @param it The iterator within Series::iterations pointing to that
     *           iteration.
     * @return AdvanceStatus
     */
    AdvanceStatus advance(
        AdvanceMode mode,
        internal::AttributableData &file,
        iterations_iterator it);

    AdvanceStatus advance(AdvanceMode mode);

    /**
     * @brief Called at the end of an IO step to store the iterations defined
     *        in the IO step to the snapshot attribute and to store that at
     *        least one step was written.
     *
     * @param doFlush If true, flush the IO handler.
     * @param l This operation must only run at flush level write_datasets,
     *          Noop otherwise.
     */
    void flushStep(bool doFlush, FlushLevel l);

    /*
     * setIterationEncoding() should only be called by users of our public API,
     * but never internally. We need to distinguish if the iteration encoding
     * was selected explicitly or implicitly, see
     * m_iterationEncodingSetExplicitly for further details.
     */
    Series &setIterationEncoding_internal(
        IterationEncoding iterationEncoding, internal::default_or_explicit);

    /*
     * Returns the current content of the /data/snapshot attribute.
     * (We could also add this to the public API some time)
     */
    std::optional<std::vector<IterationIndex_t>> currentSnapshot();

    AbstractIOHandler *runDeferredInitialization();

    AbstractIOHandler *IOHandler();
    AbstractIOHandler const *IOHandler() const;

    /* adios2::Mode::ReadRandomAccess does not support reading modifiable
     * attributes. However, we need the values of /data/snapshot as a modifiable
     * attribute, so this function quickly opens the file in adios2::Mode::Read
     * and retrieves the changings values over time.
     * Return std::nullopt if /data/snapshot is not present.
     */
    std::optional<std::vector<std::vector<IterationIndex_t>>>
    preparseSnapshots();

    Snapshots makeRandomAccessSnapshots();
    Snapshots makeSynchronousSnapshots();
    /* Should adios2::Variable<T>::SetStepSelection() be used for accessing
     * steps?
     */
    [[nodiscard]] bool randomAccessSteps() const;

    std::vector<std::string> availableDatasets();
}; // Series

namespace debug
{
    void printDirty(Series const &);
}
} // namespace openPMD

// Make sure that this legacy header is always included if Series.hpp is
// included, otherwise Series::readIterations() cannot be used
#include "openPMD/ReadIterations.hpp"
