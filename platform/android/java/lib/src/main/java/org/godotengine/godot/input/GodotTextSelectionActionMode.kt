/**************************************************************************/
/*  GodotTextSelectionActionMode.kt                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

package org.godotengine.godot.input

import org.godotengine.godot.Godot
import org.godotengine.godot.GodotLib
import org.godotengine.godot.R

import android.graphics.Rect
import android.view.ActionMode
import android.view.Menu
import android.view.MenuItem
import android.view.View

internal class GodotTextSelectionActionMode(private val godot: Godot) : ActionMode.Callback2() {
	private var actionMode: ActionMode? = null
	private val contentRect = Rect()
	private var editable = false
	private var hasSelection = false
	private var clipboardHasText = false
	private var canSelectAll = false
	private var secret = false
	private var suppressClosedCallback = false

	private fun addAction(menu: Menu, id: Int, label: String, iconRes: Int) {
		val item = menu.add(Menu.NONE, id, Menu.NONE, label)
		item.setIcon(iconRes)
		item.setShowAsAction(MenuItem.SHOW_AS_ACTION_ALWAYS)
	}

	override fun onCreateActionMode(mode: ActionMode?, menu: Menu?): Boolean {
		if (mode == null || menu == null) {
			return false
		}
		actionMode = mode
		addAction(menu, ACTION_CUT, "Cut", R.drawable.ic_text_selection_cut)
		addAction(menu, ACTION_COPY, "Copy", R.drawable.ic_text_selection_copy)
		addAction(menu, ACTION_PASTE, "Paste", R.drawable.ic_text_selection_paste)
		addAction(menu, ACTION_SELECT_ALL, "Select All", R.drawable.ic_text_selection_select_all)
		return true
	}

	override fun onPrepareActionMode(mode: ActionMode?, menu: Menu?): Boolean {
		if (menu == null) {
			return false
		}
		menu.findItem(ACTION_CUT)?.isEnabled = editable && hasSelection && !secret
		menu.findItem(ACTION_COPY)?.isEnabled = hasSelection && !secret
		menu.findItem(ACTION_PASTE)?.isEnabled = editable && clipboardHasText
		menu.findItem(ACTION_SELECT_ALL)?.isEnabled = canSelectAll
		return true
	}

	override fun onActionItemClicked(mode: ActionMode?, item: MenuItem?): Boolean {
		val action = when (item?.itemId) {
			ACTION_CUT -> ACTION_CUT
			ACTION_COPY -> ACTION_COPY
			ACTION_PASTE -> ACTION_PASTE
			ACTION_SELECT_ALL -> ACTION_SELECT_ALL
			else -> return false
		}
		GodotLib.onTextSelectionAction(action)
		suppressClosedCallback = true
		mode?.finish()
		return true
	}

	override fun onDestroyActionMode(mode: ActionMode?) {
		if (actionMode === mode) {
			actionMode = null
		}
		val notifyClosed = !suppressClosedCallback
		suppressClosedCallback = false
		if (notifyClosed) {
			GodotLib.onTextSelectionActionModeClosed()
		}
	}

	override fun onGetContentRect(mode: ActionMode?, view: View?, outRect: Rect?) {
		outRect?.set(contentRect)
	}

	private fun applyState(x: Int, y: Int, width: Int, height: Int, pEditable: Boolean, pHasSelection: Boolean, pClipboardHasText: Boolean, pCanSelectAll: Boolean, pSecret: Boolean) {
		contentRect.set(x, y, x + width, y + height)
		editable = pEditable
		hasSelection = pHasSelection
		clipboardHasText = pClipboardHasText
		canSelectAll = pCanSelectAll
		secret = pSecret
	}

	fun show(x: Int, y: Int, width: Int, height: Int, pEditable: Boolean, pHasSelection: Boolean, pClipboardHasText: Boolean, pCanSelectAll: Boolean, pSecret: Boolean) {
		godot.runOnHostThread {
			applyState(x, y, width, height, pEditable, pHasSelection, pClipboardHasText, pCanSelectAll, pSecret)
			suppressClosedCallback = false
			val currentMode = actionMode
			if (currentMode != null) {
				currentMode.invalidate()
				currentMode.invalidateContentRect()
				return@runOnHostThread
			}
			val view = godot.renderView?.view
			if (view == null) {
				GodotLib.onTextSelectionActionModeClosed()
				return@runOnHostThread
			}
			val newMode = view.startActionMode(this, ActionMode.TYPE_FLOATING)
				?: godot.getActivity()?.window?.decorView?.startActionMode(this, ActionMode.TYPE_FLOATING)
			if (newMode == null) {
				GodotLib.onTextSelectionActionModeClosed()
				return@runOnHostThread
			}
			actionMode = newMode
		}
	}

	fun update(x: Int, y: Int, width: Int, height: Int, pEditable: Boolean, pHasSelection: Boolean, pClipboardHasText: Boolean, pCanSelectAll: Boolean, pSecret: Boolean) {
		godot.runOnHostThread {
			applyState(x, y, width, height, pEditable, pHasSelection, pClipboardHasText, pCanSelectAll, pSecret)
			val currentMode = actionMode ?: return@runOnHostThread
			currentMode.invalidate()
			currentMode.invalidateContentRect()
		}
	}

	fun hide() {
		godot.runOnHostThread {
			val currentMode = actionMode ?: return@runOnHostThread
			actionMode = null
			suppressClosedCallback = true
			currentMode.finish()
		}
	}

	companion object {
		private const val ACTION_CUT = 1
		private const val ACTION_COPY = 2
		private const val ACTION_PASTE = 3
		private const val ACTION_SELECT_ALL = 4
	}
}
