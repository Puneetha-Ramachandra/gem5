/*
 * Copyright 2026 Google LLC
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met: redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer;
 * redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution;
 * neither the name of the copyright holders nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef __CPU_O3_INJECT_QUEUE_HH__
#define __CPU_O3_INJECT_QUEUE_HH__

#include <cassert>
#include <deque>
#include <utility>

#include "cpu/inst_seq.hh"

namespace gem5
{

namespace o3
{

/**
 * Bookkeeping for the instructions injected into one thread.
 *
 * Entries start out pending. When fetch sends one down the pipeline it
 * becomes in flight, tagged with the sequence number it was given. An in
 * flight entry either commits, which retires it, or is squashed, which
 * puts it back at the head of the pending entries so that it is fetched
 * again. Every entry therefore commits exactly once, and entries commit
 * in the order they were pushed.
 */
template <class Entry> class InjectQueue
{
  private:
    /** Entries waiting to be fetched, oldest first. */
    std::deque<Entry> pending;

    /** Entries in the pipeline, oldest first, with their sequence number. */
    std::deque<std::pair<InstSeqNum, Entry>> inFlight;

  public:
    /** Add an entry after all the ones already queued. */
    void
    push(Entry entry)
    {
        pending.push_back(std::move(entry));
    }

    /** Whether there is an entry waiting to be fetched. */
    bool
    hasPending() const
    {
        return !pending.empty();
    }

    /** The next entry fetch should send down the pipeline. */
    const Entry &
    next() const
    {
        assert(hasPending());
        return pending.front();
    }

    /** The next entry was fetched and given sequence number seq_num. */
    void
    fetched(InstSeqNum seq_num)
    {
        assert(hasPending());
        assert(inFlight.empty() || inFlight.back().first < seq_num);
        inFlight.emplace_back(seq_num, std::move(pending.front()));
        pending.pop_front();
    }

    /**
     * The oldest entry in flight, which must have sequence number
     * seq_num, committed.
     */
    Entry
    committed(InstSeqNum seq_num)
    {
        assert(!inFlight.empty() && inFlight.front().first == seq_num);
        Entry entry = std::move(inFlight.front().second);
        inFlight.pop_front();
        return entry;
    }

    /**
     * All instructions younger than seq_num were squashed. The entries
     * that were in flight among them are put back at the head of the
     * pending entries, in their original order.
     *
     * @return The number of entries put back.
     */
    unsigned
    squash(InstSeqNum seq_num)
    {
        unsigned count = 0;
        while (!inFlight.empty() && inFlight.back().first > seq_num) {
            pending.push_front(std::move(inFlight.back().second));
            inFlight.pop_back();
            count++;
        }
        return count;
    }

    size_t
    numPending() const
    {
        return pending.size();
    }
    size_t
    numInFlight() const
    {
        return inFlight.size();
    }

    /** Whether every entry pushed so far has committed. */
    bool
    empty() const
    {
        return pending.empty() && inFlight.empty();
    }
};

} // namespace o3
} // namespace gem5

#endif // __CPU_O3_INJECT_QUEUE_HH__
