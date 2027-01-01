/*
 * Copyright © 2018-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "util/container/array/ordered_resizeable_array.h"

class NoteRow;

class NoteRowVector final : public OrderedResizeableArray {
public:
	/// DeluQ patch 0173: memory for a number of rows, for an array to move into when it gets them: made before anything is changed, as
	/// there may be none
	class Room {
	public:
		Room() = default;
		~Room();
		Room(Room const&) = delete;
		Room& operator=(Room const&) = delete;
		[[nodiscard]] bool make(int32_t numRows); ///< Whether there was memory for it

	private:
		friend class NoteRowVector;
		void* memory_ = nullptr;
		int32_t size_ = 0;
	};
	/// DeluQ patch 0173: up to the room's number of rows, inserting one can't fail from here on. The room is the array's then
	void moveInto(Room& room);

	NoteRowVector();
	~NoteRowVector();

	NoteRow* getElement(int32_t index);
	NoteRow* insertNoteRowAtIndex(int32_t index);
	NoteRow* insertNoteRowAtY(int32_t y, int32_t* getIndex = nullptr);
	void deleteNoteRowAtIndex(int32_t index, int32_t numToDelete = 1);
	// DeluQ patch 0081: the array's own, and the notes that wait to be started follow their rows
	void swapElements(int32_t i1, int32_t i2);
	void repositionElement(int32_t iFrom, int32_t iTo);
};
