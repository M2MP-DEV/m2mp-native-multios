// SPDX-License-Identifier: MIT
#include "stdafx.h"
#include "Semaphore.h"

CSemaphore::CSemaphore() : m_valid(false)
{
	Initialize();
}

CSemaphore::~CSemaphore()
{
	Destroy();
}

int CSemaphore::Initialize()
{
	Clear();
	m_valid = (m2_sem_init(&m_sem, 0) == 0);
	return m_valid;
}

void CSemaphore::Clear()
{
	if (!m_valid)
		return;

	m_valid = false;
	m2_sem_close(&m_sem);
	m2_sem_destroy(&m_sem);
}

void CSemaphore::Destroy()
{
	Clear();
}

// A closed or uninitialised semaphore returns at once.
int CSemaphore::Wait()
{
	if (!m_valid)
		return true;

	m2_sem_wait(&m_sem);
	return true;
}

int CSemaphore::Release(int count)
{
	if (!m_valid)
		return false;

	return m2_sem_post(&m_sem, count > 0 ? (unsigned int) count : 0u) == 0;
}
