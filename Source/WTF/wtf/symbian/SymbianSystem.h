/*
 * Copyright (C) 2026 The symbian-webkit authors.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHORS ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

// EKA2 services used by the WTF platform layer. The implementation is the
// bridge isolates Symbian headers (e32std.h clashes with WTF and libc++
// names), so this interface uses plain C types. FileSystemSymbianNative
// similarly isolates the native file-server volume API.

namespace WTF {
namespace SymbianSystem {

// A process-owned RThread handle for the calling thread; 0 on failure.
int openCurrentThread();
void closeThread(int handle);

// EKA2 otherwise removes only the thread that panics, and the rest waits for
// it forever. The pthread library clears this for the threads it starts.
void endProcessIfCurrentThreadDies();

// Threads started from now on, and the calling one, go back to the entry of
// the process when they fault (EKA2's User::SetExceptionHandler), which has to
// end the process. Only for a program whose entry does.
void enterProcessAgainOnFaults();

// Runs the calling thread below the process's normal priority, so the UI
// thread is never starved by work in the background.
void lowerCurrentThreadPriority();

// Runs the calling thread at the UI thread's priority again. EKA2 shares
// time among threads of equal priority, so work the UI thread waits for
// still runs while the UI thread is busy.
void raiseCurrentThreadPriorityToNormal();

// Runs the calling thread before the UI thread, for one that seldom runs and
// not for long, and lets it call system libraries that leave.
void raiseCurrentThreadPriorityAboveUI();

// Moves the thread of an openCurrentThread() handle to the UI thread's
// priority, or back below it: for a thread the UI thread is about to wait
// for, which threads of the UI thread's priority would otherwise hold back.
void setThreadSharesUIPriority(int handle, bool);

// Whether JIT compiler threads run at the UI thread's priority (default)
// instead of below it. Below, a busy page gives them no time: its code stays
// in the interpreter, and slower than that, as every loop then asks whether
// its compilation is ready.
void setCompilerThreadsShareUIPriority(bool);
bool compilerThreadsShareUIPriority();

// RThread::Suspend / RThread::Resume.
void suspendThread(int handle);
void resumeThread(int handle);

// RThread::Context of a suspended thread: the user register set (r0-r15,
// cpsr, ...) as words. Returns the number of words written.
size_t threadContext(int handle, uintptr_t* words, size_t capacity);

// RThread::StackInfo of the calling thread: origin is the empty-stack
// address (highest), bound the lowest valid address.
bool currentThreadStack(void*& origin, void*& bound);

// RThread::GetCpuTime of the calling thread.
int64_t currentThreadCPUTimeMicroseconds();

// RThread::Id of the calling thread, as cpu-top prints it after '#'.
unsigned currentThreadIdentifier();

// The threads of the whole system that used the most CPU time since the
// previous call, as "name=ms ..."; returns the length written.
size_t threadCPUTop(char* out, size_t capacity);

// HAL EMemoryRAM.
size_t ramSize();

// HAL EDisplayXPixels / EDisplayYPixels: the screen in its current orientation.
bool displaySize(int& width, int& height);

// Address space backed by a local RChunk. Data reservations use a
// disconnected chunk and commit page ranges on demand; executable
// reservations use a code chunk and are committed in full up front.
// Code chunks are RWX and do not support guard pages or page protections.
// Executable commit/decommit only track logical use within that allocation;
// their physical memory is retained until release(). Data chunks retain
// demand commitment, guard pages, and zero-on-recommit behavior.
void* reserve(size_t, bool executable, size_t alignment = 4096, unsigned guardPages = 0);
bool commit(void*, size_t, bool executable = false);
bool decommit(void*, size_t, bool allowExecutable = false);
void release(void*);

// User::IMB_Range.
void flushInstructionCache(void*, size_t);

// User::CommandLine as UTF-8 (truncated to capacity - 1, NUL-terminated).
// Returns the length written.
size_t commandLine(char*, size_t capacity);

// SDK hardware entropy; failure clears the complete output.
bool randomBytes(unsigned char*, size_t);

// The language of the phone as a BCP 47 tag.
const char* languageTag();

} // namespace SymbianSystem
} // namespace WTF
