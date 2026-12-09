/* Hearthhub - the launcher (Magelight UI page). GPL-3.0, see LICENSE.txt.
   Hearthhub.dll calls window.hhState(json) with the joined mods and window.hhOpen('1'/'0') as the launcher opens and
   closes (src/WebUi.cpp). The page answers with magelight.send('ui', {pick: id}) or {close: 1}.
   State: { mods: [{ name, entries: [{ id, label, desc, toggle }] }], last, hotkey (DirectInput code), keyName, scale, pad } */
(function () {
	"use strict";

	const ML = window.magelight || null;
	const $ = (id) => document.getElementById(id);
	const esc = (s) => String(s == null ? "" : s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);

	function send(obj) {
		const txt = JSON.stringify(obj || {});
		if (ML) ML.send("ui", txt);
		else console.log("ui", txt);
	}
	const sound = (n) => { try { if (ML && ML.sound) ML.sound(n); } catch (e) {} };

	// Esc (and the pad's B) goes back from a mod's page; on the first page Magelight closes the launcher with it
	let escCaptured = false;
	function escCapture(on) {
		if (on === escCaptured) return;
		escCaptured = on;
		if (ML) ML.send("__escapecapture", on ? "1" : "0");
	}

	// ------------------------------------------------------------ state
	let S = { mods: [], last: "", hotkey: 0, keyName: "", scale: 1, pad: false };
	const U = { page: -1, sel: 0, backSel: 0, open: false, done: false };

	const rows = () => (U.page < 0 ? S.mods : (S.mods[U.page] ? S.mods[U.page].entries : []));

	function startAtLast() {
		U.page = -1; U.sel = 0; U.backSel = 0; U.done = false;
		if (!S.last) return;
		S.mods.forEach((m, mi) => m.entries.forEach((e, ei) => {
			if (e.id !== S.last) return;
			U.sel = mi;
			if (m.entries.length > 1) { U.backSel = mi; U.page = mi; U.sel = ei; }
		}));
	}

	// ------------------------------------------------------------ drawing
	function fit() {
		const k = Math.min(window.innerWidth / 1920, window.innerHeight / 1080) * (S.scale || 1);
		const st = $("stage");
		st.style.transform = "scale(" + k + ")";
		st.style.left = (window.innerWidth - 1920 * k) / 2 + "px";
		st.style.top = (window.innerHeight - 1080 * k) / 2 + "px";
	}

	function hint(key, label) { return '<span class="h"><span class="dd-key">' + esc(key) + "</span>" + esc(label) + "</span>"; }

	function render() {
		const sub = U.page >= 0;
		document.body.classList.toggle("sub", sub);
		escCapture(sub && U.open);
		const list = rows();
		$("title").textContent = sub ? S.mods[U.page].name : "Hearthhub";
		$("sub").textContent = sub ? "Choose what to open." : (S.mods.length ? "Choose a mod to open its menu." : "");
		$("head").textContent = sub ? "Menus" : "Your mods";
		$("head").style.display = list.length ? "" : "none";
		$("back").innerHTML = '<span class="dd-key">' + (S.pad ? "B" : "Esc") + "</span>Back";

		if (!list.length) {
			$("list").innerHTML = '<div class="empty">No mod has joined yet. Hearthsworn, Hearthquill, Hearthframe, Hearthshop, ' +
				"Hearthsong, Skyrim Songs, Thane Lord and Hearthwardrobe show up here in their versions with Hearthhub support.</div>";
		} else {
			U.sel = Math.max(0, Math.min(U.sel, list.length - 1));
			let h = "";
			list.forEach((r, i) => {
				let name, desc, more = false;
				if (!sub) {
					name = r.name;
					if (r.entries.length === 1) {
						const e = r.entries[0];
						desc = e.label !== r.name ? (e.desc ? e.label + " — " + e.desc : e.label) : e.desc;
					} else {
						more = true;
						desc = r.entries.map((e) => e.label).join(", ");
					}
				} else {
					name = r.label;
					desc = r.desc;
				}
				h += '<div class="row' + (i === U.sel ? " sel" : "") + '" data-i="' + i + '"><span class="mark"></span><div class="txt"><div class="t">' +
					esc(name) + "</div>" + (desc ? '<div class="s">' + esc(desc) + "</div>" : "") + "</div>" +
					(more ? '<span class="more"></span>' : "") + (i < 9 && !S.pad ? '<span class="dd-key">' + (i + 1) + "</span>" : "") + "</div>";
			});
			$("list").innerHTML = h;
			const el = $("list").querySelector(".row.sel");
			if (el && el.scrollIntoView) el.scrollIntoView({ block: "nearest" });
		}

		let f = "";
		if (S.pad) {
			f = hint("D-pad", "Choose") + hint("A", "Open") + hint("B", sub ? "Back" : "Close");
		} else {
			const key = S.keyName && S.keyName !== "Unbound" && !sub;
			f = hint("↑ ↓", "Choose") + hint("Enter", "Open") + (sub ? hint("Esc", "Back") :
				'<span class="h"><span class="dd-key">Esc</span>' + (key ? '<span class="or">/</span><span class="dd-key">' + esc(S.keyName) + "</span>" : "") + "Close</span>");
		}
		$("hints").innerHTML = f;
	}

	function select(i) {
		const list = rows();
		if (U.done || i < 0 || i >= list.length) return;
		if (U.page < 0 && list[i].entries.length > 1) {
			U.backSel = i; U.page = i; U.sel = 0;
			sound("UIMenuOK");
			render();
			return;
		}
		const e = U.page < 0 ? list[i].entries[0] : list[i];
		U.done = true;
		sound("UIMenuOK");
		send({ pick: e.id });
	}

	function back() {
		if (U.page >= 0) {
			U.page = -1; U.sel = U.backSel;
			sound("UIMenuCancel");
			render();
		} else {
			send({ close: 1 });
		}
	}

	function move(d) {
		const n = rows().length;
		if (!n) return;
		U.sel = (U.sel + d + n) % n;
		sound("UIMenuFocus");
		render();
	}

	// ------------------------------------------------------------ input
	// DirectInput scan codes (KeyboardEvent.code), for the launcher's own key: pressed again, it closes
	const DIK = { Escape: 1, Digit1: 2, Digit2: 3, Digit3: 4, Digit4: 5, Digit5: 6, Digit6: 7, Digit7: 8, Digit8: 9, Digit9: 10, Digit0: 11, Minus: 12, Equal: 13, Backspace: 14, Tab: 15, KeyQ: 16, KeyW: 17, KeyE: 18, KeyR: 19, KeyT: 20, KeyY: 21, KeyU: 22, KeyI: 23, KeyO: 24, KeyP: 25, BracketLeft: 26, BracketRight: 27, Enter: 28, ControlLeft: 29, KeyA: 30, KeyS: 31, KeyD: 32, KeyF: 33, KeyG: 34, KeyH: 35, KeyJ: 36, KeyK: 37, KeyL: 38, Semicolon: 39, Quote: 40, Backquote: 41, ShiftLeft: 42, Backslash: 43, KeyZ: 44, KeyX: 45, KeyC: 46, KeyV: 47, KeyB: 48, KeyN: 49, KeyM: 50, Comma: 51, Period: 52, Slash: 53, ShiftRight: 54, NumpadMultiply: 55, AltLeft: 56, Space: 57, CapsLock: 58, F1: 59, F2: 60, F3: 61, F4: 62, F5: 63, F6: 64, F7: 65, F8: 66, F9: 67, F10: 68, NumLock: 69, ScrollLock: 70, Numpad7: 71, Numpad8: 72, Numpad9: 73, NumpadSubtract: 74, Numpad4: 75, Numpad5: 76, Numpad6: 77, NumpadAdd: 78, Numpad1: 79, Numpad2: 80, Numpad3: 81, Numpad0: 82, NumpadDecimal: 83, F11: 87, F12: 88, NumpadEnter: 156, ControlRight: 157, NumpadDivide: 181, AltRight: 184, Home: 199, ArrowUp: 200, PageUp: 201, ArrowLeft: 203, ArrowRight: 205, End: 207, ArrowDown: 208, PageDown: 209, Insert: 210, Delete: 211 };
	let hotkeyArmed = false;  // (the press that opened it isn't the one that closes it: its release comes first)
	document.addEventListener("keyup", (e) => { if (S && DIK[e.code] && DIK[e.code] === S.hotkey) hotkeyArmed = true; });

	document.addEventListener("keydown", (e) => {
		if (!U.open || U.done) return;
		if (S.hotkey && DIK[e.code] === S.hotkey && e.code !== "Escape") {
			e.preventDefault();
			if (hotkeyArmed) send({ close: 1 });
			return;
		}
		switch (e.key) {
		case "ArrowUp": case "w": case "W": e.preventDefault(); move(-1); return;
		case "ArrowDown": case "s": case "S": e.preventDefault(); move(1); return;
		case "Enter": case " ": case "ArrowRight": case "d": case "D": e.preventDefault(); select(U.sel); return;
		case "ArrowLeft": case "Backspace": case "a": case "A": e.preventDefault(); back(); return;
		case "Escape":
			if (U.page >= 0) { e.preventDefault(); back(); }  // (on the first page Magelight closes it)
			return;
		case "Tab": e.preventDefault(); return;
		default: break;
		}
		if (/^Digit[1-9]$/.test(e.code) || /^Numpad[1-9]$/.test(e.code)) {
			e.preventDefault();
			const i = parseInt(e.code.slice(-1), 10) - 1;
			if (i < rows().length) { U.sel = i; select(i); }
		}
	});

	$("list").addEventListener("mousemove", (e) => {
		const r = e.target.closest(".row");
		if (!r) return;
		const i = +r.dataset.i;
		if (i !== U.sel) { U.sel = i; render(); }
	});
	$("list").addEventListener("click", (e) => {
		const r = e.target.closest(".row");
		if (r) select(+r.dataset.i);
	});
	$("back").addEventListener("click", back);
	document.addEventListener("contextmenu", (e) => { e.preventDefault(); if (U.open) back(); });

	// ------------------------------------------------------------ from the plugin
	window.hhState = function (json) {
		try { S = typeof json === "string" ? JSON.parse(json) : json; } catch (e) { return; }
		S.mods = S.mods || [];
		if (!U.open) startAtLast();
		fit();
		render();
	};
	window.hhOpen = function (on) {
		const open = on === "1" || on === 1 || on === true;
		U.open = open;
		document.body.classList.toggle("shown", open);
		if (open) {
			hotkeyArmed = false;
			startAtLast();
			render();
		} else {
			escCapture(false);
		}
	};
	window.addEventListener("resize", fit);

	if (ML && ML.on) { ML.on("hhState", window.hhState); ML.on("hhOpen", window.hhOpen); }
	fit();
	render();
	if (ML) send({ ready: 1 });
	else {  // a browser: mock.js shows what the game would
		const s = document.createElement("script");
		s.src = "mock.js";
		document.body.appendChild(s);
	}
})();
