#pragma once

// A sort whose time does not depend on the order of the input, for lists that come from a file. Not stable, takes no memory.

#include <stddef.h>

namespace srmd {

template <class T, class Less> void HeapSort(T* a, size_t n, Less less)
{
	const auto sink = [a, &less](size_t at, size_t end)
	{
		const T v = a[at];
		for (size_t child; (child = 2 * at + 1) < end; at = child)
		{
			if (child + 1 < end && less(a[child], a[child + 1])) ++child;
			if (!less(v, a[child])) break;
			a[at] = a[child];
		}
		a[at] = v;
	};
	for (size_t i = n / 2; i--;) sink(i, n);
	while (n > 1)
	{
		const T last = a[--n];
		a[n] = a[0];
		a[0] = last;
		sink(0, n);
	}
}

}	// namespace srmd
