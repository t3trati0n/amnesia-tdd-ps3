/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef HPL_PS3_SMALL_FILES_H
#define HPL_PS3_SMALL_FILES_H

#if defined(HPL2_PS3)

#include <cstddef>
#include <string>
#include <vector>

namespace hpl {

	/*
	 * Every open or stat costs the PS3's HDD 10-30 ms, and the game reads sound
	 * descriptions, particle systems and materials, and asks for the size of
	 * each sound it plays, in the middle of play. All of these files together
	 * are 2 MB, so they are kept in RAM, read from one pack file.
	 *
	 * The pack is made at the first start and again when the list of files
	 * changes. After editing a file in place, delete smallfiles.pack.
	 */
	void PS3SmallFilesLoad(const std::vector<std::string>& avPaths);

	/** The bytes of a file, or NULL if it is not one of the small files. */
	const char* PS3SmallFileData(const std::string& asPath, size_t& alSize);

	/** The size of a file. Asks the HDD at most once per file. */
	unsigned long PS3SmallFileSize(const std::string& asPath);
}

#endif
#endif
