// SPDX-License-Identifier: MIT
// Replacement for the engine's CSemaphore on top of m2_sem (integration point ES3).
// Same class name and member functions, so callers stay unchanged.
#ifndef M2NATIVE_REFERENCE_SEMAPHORE_H
#define M2NATIVE_REFERENCE_SEMAPHORE_H

#include <m2native/sync.h>

class CSemaphore
{
	private:
		m2_sem	m_sem;
		bool	m_valid;

	public:
		CSemaphore();
		~CSemaphore();

		int	Initialize();
		void	Clear();
		void	Destroy();
		int	Wait();
		int	Release(int count = 1);
};

#endif
