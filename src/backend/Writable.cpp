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
#include "openPMD/backend/Writable.hpp"

#include "openPMD/IO/AbstractIOHandler.hpp"
#include "openPMD/Series.hpp"
#include "openPMD/backend/Attributable.hpp"

#include <stdexcept>

#include <atomic>

namespace openPMD
{
namespace
{
    WritableId nextWritableId()
    {
        static std::atomic<WritableId> counter{0};
        return counter.fetch_add(1, std::memory_order_relaxed);
    }
} // namespace

Writable::Writable(std::shared_ptr<internal::SharedAttributableData> &self)
    : m_weakOwner{self}, m_id{nextWritableId()}
{}

Writable *Writable::parent() const
{
    auto parent = m_weakParent.lock();
    return parent ? &parent->m_writable : nullptr;
}

std::shared_ptr<internal::AttributableData> Writable::attributable() const
{
    auto owner = m_weakAttributable.lock();
    if (!owner)
    {
        throw error::Internal(
            "[Writable] Internal error: Writable has no owning "
            "AttributableData.");
    }
    return owner;
}

Writable::~Writable()
{
    if (!IOHandler)
    {
        return;
    }
    auto &optional = *IOHandler;
    if (!optional.has_value())
    {
        return;
    }
    /*
     * Enqueueing a pointer to this object, which is now being deleted, for
     * verbose logging only. The DEREGISTER task must not dereference it, and
     * identifies this Writable solely by its stable id.
     */
    (*optional)->enqueue(
        IOTask(this, Parameter<Operation::DEREGISTER>(parent(), this->id())));
}

template <bool flush_entire_series>
void Writable::seriesFlush(std::string backendConfig, bool flush_io_handler)
{
    seriesFlush<flush_entire_series>(
        internal::FlushParams{FlushLevel::UserFlush, std::move(backendConfig)},
        flush_io_handler);
}
template void
Writable::seriesFlush<true>(std::string backendConfig, bool flush_io_handler);
template void
Writable::seriesFlush<false>(std::string backendConfig, bool flush_io_handler);

template <bool flush_entire_series>
void Writable::seriesFlush(
    internal::FlushParams const &flushParams, bool flush_io_handler)
{
    Attributable impl;
    impl.setData(attributable());
    auto [iteration_internal, series_internal] = impl.containingIteration();
    if (iteration_internal)
    {
        (*iteration_internal)->asInternalCopyOf<Iteration>().touch();
    }
    auto series = series_internal->asInternalCopyOf<Series>();
    auto [begin, end] = [&, &iteration_internal_lambda = iteration_internal]()
        -> std::pair<Series::iterations_iterator, Series::iterations_iterator> {
        if (!flush_entire_series)
        {
            if (!iteration_internal_lambda.has_value())
            {
                throw std::runtime_error(
                    "[Writable::seriesFlush()] Requested flushing the "
                    "containing Iteration, but no Iteration was found?");
            }
            auto it = series.iterations.begin();
            auto end_lambda = series.iterations.end();
            for (; it != end_lambda; ++it)
            {
                if (&it->second.Iteration::get() == *iteration_internal_lambda)
                {
                    auto next = it;
                    ++next;
                    return {it, next};
                }
            }
            throw std::runtime_error(
                "[Writable::seriesFlush()] Found a containing Iteration that "
                "seems to not be part of the containing Series?? You might try "
                "running this with `flushing_entire_series=false` as a "
                "workaround, but something is still wrong.");
        }
        else
        {
            return {series.iterations.begin(), series.iterations.end()};
        }
    }();
    series.flush_impl(begin, end, flushParams, flush_io_handler);
}
template void Writable::seriesFlush<true>(
    internal::FlushParams const &flushParams, bool flush_io_handler);
template void Writable::seriesFlush<false>(
    internal::FlushParams const &flushParams, bool flush_io_handler);
} // namespace openPMD
