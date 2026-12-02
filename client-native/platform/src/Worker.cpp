// SPDX-License-Identifier: MIT
// Platform::Worker: a background thread woken by a counter (std::thread,
// std::condition_variable), replaces _beginthreadex + Win32 semaphores.
#include "../include/Platform.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace Platform
{
	struct Worker::State
	{
		std::mutex mutex;
		std::condition_variable wake;
		std::condition_variable ended;
		int pending = 0;
		bool stop = false;
		bool running = false;
		std::function<void()> onWake;
	};

	Worker::Worker() : m_state(std::make_shared<State>()) {}

	Worker::~Worker()
	{
		Stop(10000);
	}

	bool Worker::Start(std::function<void()> onWake)
	{
		std::lock_guard<std::mutex> lock(m_state->mutex);
		if (m_state->running)
			return false;
		m_state->onWake = std::move(onWake);
		m_state->stop = false;
		m_state->pending = 0;
		m_state->running = true;
		// the thread owns a reference to the state: it may outlive the Worker
		// when Stop() gives up waiting
		std::thread([s = m_state] {
			for (;;)
			{
				{
					std::unique_lock<std::mutex> lock(s->mutex);
					s->wake.wait(lock, [&] { return s->pending > 0 || s->stop; });
					if (s->stop)
						break;
					--s->pending;
				}
				s->onWake();
			}
			std::lock_guard<std::mutex> lock(s->mutex);
			s->running = false;
			s->ended.notify_all();
		}).detach();
		return true;
	}

	void Worker::Signal()
	{
		{
			std::lock_guard<std::mutex> lock(m_state->mutex);
			++m_state->pending;
		}
		m_state->wake.notify_one();
	}

	bool Worker::Stop(unsigned timeoutMs)
	{
		std::unique_lock<std::mutex> lock(m_state->mutex);
		if (!m_state->running)
			return true;
		m_state->stop = true;
		m_state->wake.notify_all();
		return m_state->ended.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return !m_state->running; });
	}

	bool Worker::IsRunning() const
	{
		std::lock_guard<std::mutex> lock(m_state->mutex);
		return m_state->running;
	}
}
