/* Hearthhub - a preview of the launcher in a browser (never loaded in game). GPL-3.0, see LICENSE.txt. */
(function () {
	const q = new URLSearchParams(location.search);
	const mods = [
		{ name: "Hearthframe", entries: [{ id: "Hearthframe.Gallery", label: "Gallery", desc: "Your pictures (looking at a hung one: its menu)" }] },
		{ name: "Hearthquill", entries: [{ id: "Hearthquill.Desk", label: "Writing desk", desc: "Write, bind, print and sell your books" }] },
		{ name: "Hearthwardrobe", entries: [{ id: "Hearthwardrobe.Wardrobe", label: "Wardrobe", desc: "Outfits, wigs and hair colour for you and the people you look at" }] },
		{ name: "Hearthshop", entries: [{ id: "Hearthshop.Ledger", label: "Shop ledger", desc: "Buy, run and furnish your shops; settings" }] },
		{ name: "Hearthsong", entries: [
			{ id: "Hearthsong.Widget", label: "Show / hide the widget", desc: "The music widget on screen, or out of the way", toggle: true },
			{ id: "Hearthsong.Cursor", label: "Cursor mode", desc: "A cursor to click, move and resize the widget" },
			{ id: "Hearthsong.Settings", label: "Settings", desc: "Look, size, behaviour and keys" }] },
		{ name: "Hearthsworn", entries: [{ id: "Hearthsworn.Ledger", label: "Guild ledger", desc: "Your guild: members, requests, ranks and settings" }] },
		{ name: "Skyrim Songs", entries: [{ id: "SkyrimSongs.Instrument", label: "Take out your instrument", desc: "Play the lute or the flute where you stand" }] },
		{ name: "Thane Lord", entries: [{ id: "ThaneLord.Rolls", label: "The rolls", desc: "Your holds' houses and taxes (looking at a door: that house)" }] },
	];
	document.body.style.background = "#2d3530 radial-gradient(ellipse at 40% 30%, #5c6a5d, #1c211e)";
	window.hhState(JSON.stringify({
		mods: q.has("empty") ? [] : mods,
		last: q.get("last") || "Hearthsworn.Ledger",
		hotkey: 61, keyName: "F3", scale: 1, pad: q.has("pad"),
	}));
	window.hhOpen("1");
})();
