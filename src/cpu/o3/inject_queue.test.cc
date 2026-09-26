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

#include <gtest/gtest.h>

#include <vector>

#include "cpu/o3/inject_queue.hh"

using namespace gem5;

using Queue = o3::InjectQueue<int>;

TEST(InjectQueue, EntriesCommitInOrder)
{
    Queue q;
    EXPECT_TRUE(q.empty());
    q.push(10);
    q.push(11);
    EXPECT_TRUE(q.hasPending());
    EXPECT_EQ(q.next(), 10);

    q.fetched(5);
    EXPECT_EQ(q.next(), 11);
    q.fetched(8);
    EXPECT_FALSE(q.hasPending());
    EXPECT_EQ(q.numInFlight(), 2);

    EXPECT_EQ(q.committed(5), 10);
    EXPECT_EQ(q.committed(8), 11);
    EXPECT_TRUE(q.empty());
}

TEST(InjectQueue, SquashedEntriesAreFetchedAgain)
{
    Queue q;
    for (int i = 0; i < 4; i++) {
        q.push(i);
    }
    q.fetched(10);
    q.fetched(11);
    q.fetched(12);

    // Everything younger than 10 is squashed: entries 1 and 2 come back,
    // ahead of entry 3 which was never fetched.
    EXPECT_EQ(q.squash(10), 2);
    EXPECT_EQ(q.numInFlight(), 1);
    EXPECT_EQ(q.numPending(), 3);
    EXPECT_EQ(q.next(), 1);

    EXPECT_EQ(q.committed(10), 0);
    q.fetched(20);
    q.fetched(21);
    q.fetched(22);
    EXPECT_EQ(q.committed(20), 1);
    EXPECT_EQ(q.committed(21), 2);
    EXPECT_EQ(q.committed(22), 3);
    EXPECT_TRUE(q.empty());
}

TEST(InjectQueue, SquashOfOlderInstructionsKeepsEntries)
{
    Queue q;
    q.push(0);
    q.fetched(30);

    // A squash that only removes younger instructions leaves it in flight.
    EXPECT_EQ(q.squash(30), 0);
    EXPECT_EQ(q.squash(31), 0);
    EXPECT_EQ(q.numInFlight(), 1);

    // A squash that includes it puts it back.
    EXPECT_EQ(q.squash(29), 1);
    EXPECT_EQ(q.numInFlight(), 0);
    EXPECT_EQ(q.next(), 0);
}

TEST(InjectQueue, RepeatedSquashesPreserveOrder)
{
    Queue q;
    for (int i = 0; i < 3; i++) {
        q.push(i);
    }

    InstSeqNum sn = 100;
    for (int round = 0; round < 3; round++) {
        while (q.hasPending()) {
            q.fetched(sn++);
        }
        q.squash(0);
    }
    std::vector<int> order;
    while (q.hasPending()) {
        order.push_back(q.next());
        q.fetched(sn);
        order.back() = q.committed(sn++);
    }
    EXPECT_EQ(order, (std::vector<int>{0, 1, 2}));
}
