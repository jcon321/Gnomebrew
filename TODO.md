# TODO

Work after 1.0 that isn't game logic: the client showing and handling what the server sends, with no
rules of its own.

**Badges.** Every numbered item and every entry under one starts with one:

- **[DONE]**: done, nothing left.
- **[PARTLY]**: some of it done, some still to do.
- **[TODO]**: not started.
- **[UNCHECKED]**: done, but not checked live (or on Windows) yet.
- **[BLOCKED]**: waits on something outside the client (a server feature, a release).
- **[OUT]**: deliberately not brought over (README's Custom changes, Left out, or the old UI, 46).

**Labels.** Inside an entry, always in this order, only those it needs:

- **Done:** what the client does, with eqgame's functions and our files.
- **To do:** what's still missing.
- **Not checked:** done but not checked live, on Windows, or against the real client.
- **Left out:** parts kept out on purpose.
- **Notes:** findings that are neither (what EQMacEmu sends, what eqgame never runs).

## UI

1. **[UNCHECKED]** **In-game SIDL windows.**
   - **Done:** `frontend/window_manager.*` (drag, resize, close, minimize, focus order, fading,
     `UI_<char>_<server>.ini`, BGTint and BGType drawn, the window menu and the color picker:
     `CContextMenuManager`, `CColorPickerWnd`).
   - **[DONE]** **The windows' own menus** over the default one.
     - **Done:** `WindowManager::AddMenu`, `SetMenu`, `SetWindowMenu` (CXWnd's 0x12c), checked and
       disabled items (`MenuItem::checked`, `enabled`) and `menu_opening` to fill a menu as it
       opens. The chat windows' (see 3). The player and group windows'
       (`FrontEnd::BuildPetMenus`, `PetMenuPick`, `StorePetbars`: `CPlayerWnd::CreateLocalMenu`
       @0042ef32 and `CGroupWnd::CreateLocalMenu` @0041f30d, "Window" over a separator and a checked
       "Pet Display" (3126, id 0x32); their WndNotification flips the flag,
       `GameValues::player_pets` for PetHP and `Group::show_pets` for the pet gauges, kept as
       `Petbars` in the UI ini by their LoadIniInfo and StoreIniInfo).
     - **Notes:** `CContextMenuManager::AddMenu` (@00417ed4) has no other callers than
       `CreateDefaultMenu`, `CChatManager::InitContextMenu` and those two `CreateLocalMenu`s.
   - **[DONE]** **Lock** (CXWnd's `LockEnable`, 0x13).
     - **Done:** `WindowManager::SetLockable`: 1 from `CXWnd::CXWnd`, 0 for the bag windows
       (`CContainerWnd::CContainerWnd`, `Containers::AddWindows`); the window menu's Lock disabled
       for them (`WarnDefaultMenu`) and its pick doing nothing (`HandleWindowMenuCommands` 0x10).
   - **[DONE]** **The keys' window** (`WindowManager::Focused`, `FocusedControl`, `HasKeys`,
     `SetFocus`).
     - **Done:** HandleLButtonDown's SetFocusWnd of what FindWnd found (the window on its title bar
       or border, else the deepest control under the press), CXWnd::SetFocus from the book's and the
       spellbook's Activate, OnWindowShown's ClrFocus. A window's HandleKeyboardMsg (the item
       display's, the help window's, the note window's, the book's) sees a key only while the window
       itself has the focus: a control's (CXWnd's, `TranslateKeyboardMsg` @00574e80) returns 0, so
       HandleKeyboardMsg's second call, to the parent, never runs for a stock control. Ours keeps
       the edit boxes' focus group apart. SetFocusWnd's CXWnd+0x18 chain
       (`WindowManager::SetFocusProxy`: only the social editor's twenty color swatches have one, its
       window), and `ProcessWindowTransitions`' key repeat (`FrontEnd::TrackKeyRepeat`,
       `RepeatKeys`: a key held goes again to whatever has the keys from 350 ms, every 50 ms; the
       host's repeats dropped in the zone). A press on anything else in an edit box's window (another
       control, its title bar or border, an empty part) takes the keys from the box (SetFocusWnd's
       `CEditWnd::OnKillFocus`: `WindowManager::OnMouse` clears the window's `SidlWindow::Focus`),
       but for the social editor's swatches (its OnSetFocus @00432e61 hands them back).
     - **Left out:** a press on another window takes the keys from an edit box or the chat line in
       eqgame too (HandleLButtonDown's SetFocusWnd of any window it finds); ours keeps them until
       another edit box takes them, so Shift+click linking an item into the chat line (README's
       Custom changes) works through the press on the slot.
     - **Left out:** a held key repeats the character its press typed (WM_CHAR); eqgame's edit box
       looks the scan code up again each time (DIMapLookupChar), so a Shift pressed or let go
       meanwhile changes it there. No gameplay difference, and a lookup per repeat (README's Left
       out).
   - **[DONE]** **Edit boxes** (`CEditWnd`, @005a1ed0 on): the keys go to one of them (a chat
     window's, the social editor's, the quantity window's, the color picker's, the friends window's
     and the text entry's: `FrontEnd`'s focus group).
     - **Done:** a single-line box's caret and selection (`frontend/edit_box.*`: HandleKeyboardMsg's
       Backspace, Delete, Shift+Delete and Shift with the arrows, Home and End; HandleLButtonDown,
       Shift+click and the drag; ReplaceSelection with FilterInputStr's markers kept out; the
       selection drawn inverse and the caret blinking). A multi-line box's caret, selection and
       scrolling (`WrapTextToWidth`'s lines, `SelectableCharFromPoint` by row, Shift+Home and
       Shift+End on a line, `GetCaretPt`'s line-end caret, `CalculateScrollRange` and
       `EnsureCaretVisible`), and `SetEditable(false)` (the book's pages). FilterInputStr's
       AlphaNumericOnly (`edit_filter`: 1 and 2 letters, 3 digits, the Bazaar search's price boxes,
       4 letters and digits). The inspect window's bio and the player notes (29) are built.
     - **Done:** masked text (`GetMaskedText`, `Control::masked`), though no element of SIDL.xml sets
       its style (0x20000), so no box in eqgame has it.
     - **Left out:** the IME: an English client never makes a `CIMEManager` (README's Left out).
     - **Notes:** `processClipboardText` is voice dictation: eqgame has no paste.
   - **[UNCHECKED]** **STML boxes** (`CStmlWnd`).
     - **Done:** `frontend/stml.*`: ParseSTML's tags, fonts, colors, entities and line breaking,
       tables, `<HEAD>`'s `<TITLE>`, and every kind of link with its target (`HandleStmlAction`,
       `frontend/stml_window.*`: `_BLANK`'s window). `<BODY>`'s `BACKGROUND`
       (`SidlDefinitions::SetBackground`), and the horizontal scroll of a table wider than its box
       (`UpdateHorizontalScrollPosition` @00586a20), with the skin's `Style_HScroll`. Checked by
       `parser_tests` and `frontend_preview ... help`.
     - **Not checked:** modded help files on Windows.
     - **Notes:** VLINK, BGCOLOR and a table's alignment, borders and sizes are read by eqgame and never
       used. The chat window (an STML box in eqgame) wraps on its own: there the rows of one wrapped
       line are 2 pixels further apart than ours, separate lines not (`AppendSTML` @00587090).
   - **[DONE]** **Lists** (`CListWnd`).
     - **Done:** a column's separator dragged on the lists that allow it (+0x13c: the AA window's
       and the raid window's; `SidlWindow::Press`, `SeparatorRect`, ShiftColumnSeparator's 10 least,
       the resize cursor).
     - **Done:** `DrawColumnSeparators` (@0057abd0: `A_DividerVertical` down each separator of those).
     - **Left out:** the list's own `Sort` (@0057cb00, vtable 0x11c), Shift and Ctrl selection
       (`ToggleSel` @00579b10 and `ExtendSel` @00579be0, from `HandleListItemClick` @0057bff0 on a
       list with style 0x20000) and editing a cell in place (`CloseAndUpdateEditWindow` @0057c530,
       a column with flag 1): eqgame never uses them. Nothing calls `Sort`, directly or through
       the vtable; each window sorts its own rows (`CBazaarSearchWnd::SortItemList` @0040581e,
       `CTrainWnd::SortNames`, `CTrackingWnd::DoTrackSort`, `CRaidWnd::ResortRaidGroupList`), as
       ours do. Only `showFileSelectionDialog` sets 0x20000 (@0041b2d3), for an owner's 0x100,
       which no owner passes. Every column's flags are 0: the UI template's
       (`CreateXWndFromTemplate`), and `AddColumn`'s third argument in the context menu, video
       modes, combo box and IME lists.
     - **Notes:** `LoadIniListWnd` and `StoreIniListWnd` only ever run for the Bazaar search
       window's ItemList (`<window>` section, `ItemList_ColWidth_<n>`), whose +0x13c its constructor
       sets (33). `BazaarSearch::Sort` orders as `SortItemList` does: names all upper case, sellers
       case-sensitive (`strcmp`), price and stat as numbers, ties in their first order both ways.
   - **[UNCHECKED]** **UI skins** (`LoadSidlSkin` in `frontend/sidl.*`, `FrontEnd::UseSkin`,
     `ReloadUI`, `DeactivateMainUI`, `BuildZoneWindows(reload, use_ini)`).
     - **Done:** `CDisplay::InitNewUI`'s skin, each file not in `uifiles/<skin>` from
       `uifiles/default` (`_XMLRead`, `getTextureRenderContext`), the default skin with "Error
       loading skin" when it doesn't load; character select's from Gnomebrew.ini's `[Defaults]
       UISkin`, the character's from the UI ini's `[Main] UISkin` as the world's entered;
       `CDisplay::ReloadUI` (@004a1465) from DoPassageOfTime after /loadskin, with `DAT_0062a78c`'s
       Use INI and eqstr 3146 from `IsAllValid` (`SidlWindow::CheckChildren`, the windows'
       `GetChildItem`).
     - **Done:** `IsAllValid` over the children eqgame's own constructors ask for
       (`frontend/window_children.*`), the chat windows' too, as the world's entered and on a reload;
       a GM's `EQUI_GUIDE.xml`; and a message box and the end of the game when not even the default
       skin loads (`GameData::fatal`).
     - **Not checked:** that message box on Windows; a GM's skin in the game (none of the skins here has
       an `EQUI_GUIDE.xml`).
   - **[UNCHECKED]** **Cursors.**
     - **Done:** the resize and drag cursors are the SIDL ones, and the usual cursor on eqgame's
       screens (character select and creation, the zone) is `A_DefaultCursor`
       (`CXWndManager::GetCursorToDisplay` @005a0690, `FrontEnd::DrawDefaultCursor`); eqmain's
       screens keep `cursor.bmp`.
     - **Not checked:** on Windows, or on a replay (no recording or server was at hand).
2. **[UNCHECKED]** **Display-only windows**, showing what the server already sends:
   - **[DONE]** **Player window** and **target window** (`frontend/game_values.*`, gauges in
     `sidl.cpp`).
     - **Done:** targeting ourselves: F1 and clicking our model in the chase view. The XP and AA
       gauges (EQTypes 4, 5) are OP_ExpUpdate's and OP_AAExpUpdate's 0..330 * 3.03031.
   - **[DONE]** **Group** (`frontend/group.*`, the zone's OP_GroupInvite, OP_GroupCancelInvite,
     OP_GroupFollow and OP_GroupUpdate in `ZoneSession`).
     - **Done:** msg_wldgroup's actions, CheckForGroupChanges on each profile, CEverQuest_doInvite
       and doUnInvite, CEverQuest_Invite, AcceptGroupInvite and CEverQuest_Disband with their
       messages, from /invite, /disband, the group window's and Actions window's buttons and the
       Invite/follow and Disband keys; the group window (`CGroupWnd::UpdateButtons`: Follow and
       Decline while invited, Invite and Disband enabled as eqgame enables them) with the members'
       names and HP gauges (EQTypes 11..15; out of the zone, -2) and their pets' (17..21); a gauge
       clicked targets by its EQType (setTargetBasedOnIndex), Target party member 1..5 a member and
       then their pet, and the leader's Disband removes the member selected (by those or a click on
       them in the world). /makeleader (@004f397d, OP_GroupUpdate 8) and /lfg (@004f9518,
       OP_LFGCommand; off on joining, sent again on entering a zone). Checked live with a second
       player (`eqclient --group-invite`, `--group-accept`; `frontend_preview ... group`). The
       raid's branches (5087; doInvite's why 4 and 5; msg_wldgroup 7 and 9's CRaid::ResetFromDeath)
       ask `frontend/raid.*`. CEverQuest_Disband goes as a camp ends (ProcessGameLoop's 0xca).
     - **Notes:** AcceptGroupInvite's OP_GroupFollow2 (0x4042, for an invitation that came as
       OP_GroupInvite2) never comes up: EQMacEmu's `Handle_OP_GroupInvite2` hands every invitation
       on as OP_GroupInvite.
   - **[UNCHECKED]** **Buff window** (`frontend/buffs.*`, `game_windows.cpp`).
     - **Done:** our buffs from the profile, those landing on us (HitBySpell's FindAffectSlot
       stacking and overwriting), `OP_Buff`, the 6 s tick and its expiry, clicking a beneficial one
       off, their icons on red or blue, names (tooltips and EQTypes 45..59) and the blink in their
       last ticks, and the time left on each icon (ours, `BuffTimers`). Their effects count in the stats, resists, AC, max HP (worked out as `Max_HP`
       does, not the zone's), max mana and our speed (SoW, snares, roots).
     - **Done:** what their effects do as they land and fade (`Buffs::effects`,
       `FrontEnd::BuffEffect`, HitBySpell's loop and RemovePCAffectex), for levitation (SPA 57:
       Levitate's SpawnAppearance 0x13, LevitationState 2: see 22's Flying and levitating), invisibility (12, 28, 29:
       UpdateMyVisibleStatus), seeing invisible (13: CanISeeInvis in `InvisibleToMe`, a target lost
       as it fades), infravision and ultravision (65, 66: Vision1 and 2 over the race's), the lens
       (87: SetViewAngle), Bind Sight (73: SetViewActorByName, the camera from the target's eyes;
       1275..1277; no target 214 and the buff cleared), Locate Corpse (77: eqspa_locate_corpse),
       blindness (20 and 34: ActorInfo+0x18d, RealRender_World's ClearScreen over the world; 34's
       stays to the next zone), fear and charm by another (23, 22:
       `EQPlayer::HandoverControlToZoneserver`'s 1461; the zone's OP_FreezeClientControl does the
       rest) and the Eye of Zomm (67: ProcessAffects finds "Eye_of_<name>" each tick,
       `ZoneSession::PlayerByPartialName`, and it's pinstCharSpawn, walked by the keys with a
       PlayerMovement of its own, `ZoneView::Steer`, its OP_ClientUpdate sent with its id, and the
       view actor; RemovePCAffectex and ~EQPlayer of the eye hand us back), and
       HandleSpecialPCAffects(1) as we're made in a zone (the zone-only buffs, 67, 31, 58, 22, 23,
       73 and 64, taken off, an enchanter's illusion kept with Permanent Illusion; 20 and 34 blind
       us again).
     - **Done:** a spell with no duration landing on us does HitBySpell's own branches: Bind
       Affinity (25: `EQWorldData::IsNoBindZone`, `InSpecialBindSpot`, FV's rules and the zone's
       time type; ZoneBound set and SavePC, or 105 / 259), Gate (26: 98 in 100, our bind, MoveToZone
       6, else 260), Shadow Step (42: `CDisplay::IsValidTeleport` over 10001 random tries, refusing
       only a zone line, else 12399) and the teleports (83, 88, 145: the spell's zone and base
       values, the evacuations to "same" at the safe point, Decession only from our group, Succor's
       1 in 100; MoveToZone 7), and the rest (`FrontEnd::SpellSense`, `SpellSenseTraps`,
       `SpellDetectMagic`, `SpellIdentify`, `SpellItemStats`, `SpellPreserveCorpse`,
       `SpellRezzRequest`, `FindClosest` @004bfb72): 52..54 the nearest NPC of their body types
       targeted and faced (12471..12474), 51 the first trap switch faced (12475, 12476), 38 the
       cursor item magical or not (12451, 1562), 61 its lore ("Item Lore: %s.") and a book's
       language (12450), 62 its stats (12452..12470), 72 MSG_PRESERVE_CORPSE of a corpse target
       (12449, else 12399), 74 lying down (ChangeStance 115) and 81 OP_RezzRequest of a corpse
       target, which EQMacEmu doesn't handle. A landing illusion into race 142 or 143 with no zone
       object of its kind near empties its slot and stops there (`eqspa_change_form` @004ca8b2;
       online the form itself is OP_Illusion's).
     - **Done:** Alt+click or the right button held on a buff shows its spell's name and icon in the
       item display (HandleSpellInfoDisplay), and Alt over the window shows every buff's tooltip
       (CBuffWindow::PostDraw, `FrontEnd::DrawBuffTooltips`). Infravision or ultravision fading
       turns the glow off until the sky's next fall under 0.53
       (`ZoneView::TurnInfravisionEffectOff`); our horse levitates as we do, and keeps floating
       after the buff fades until we're off it; the eye's head gives the underwater sound while we
       walk it, and its fade lets go of a boat's helm too and keeps the eye's view on a horse
       (`ZoneView::EyeHeadToOurs`).
     - **Not checked:** the effects are checked on replay (`frontend_preview ... spells`), none
       live. No TAKP spell has 38, 51, 62 or 72 (the preview calls them by hand). The infravision
       fade, the levitating horse and the eye's head: not checked live, nor on replay.
     - **Notes:** a bard's instrument and singing mastery are offline only; online the song's
       modifier comes in OP_Action and counts in `Buffs::Total`.
   - **[DONE]** **Inventory**.
     - **Done:** name, level, class (its title from 51), deity, HP, stats and resists (base, worn
       items, the next food and drink; `GameValues::Stat`, `Resist`), AC, ATK and weight
       (`GameValues::Ac`, `Atk`, `Weight`), money, the class picture, item icons in the slots, the
       Alt. Adv. row from 51, Done, and the Skills button opening the skills window
       (`frontend/game_windows.*`), and items picked up, put down, split through the quantity window
       and put away on the character view (`core/inventory.*`). The worn items' effects
       (`GameValues::SpellTotal`, TotalSpellAffects with the items), ATK's buffs and worn ATK, the
       Resistant Discipline (`OP_DisciplineChange`) and drunkenness (STR, STA, DEX, WIS, INT, to-hit
       and defense) count, and lore duplicates go (`ZoneSession::CheckDupLoreItems`,
       `DelLoreItemDup`) after the inventory, `OP_MerchantItemPacket` and a theft. The Alt. Adv.
       button opens the AA window (CInventoryWnd::WndNotification).
     - **Notes:** only if their packets ever come: `msg_trade_final_ieq`'s (0x413e) and
       `msgStartIcon`'s (0x4030) and `msgStartInotes`' (0x4034) lore checks (EQMacEmu names none of
       the three; it sends a trade's items as `OP_MerchantItemPacket` and the start as
       `OP_CharInventory`).
   - **[DONE]** **Coins** (`Inventory::MoveMoney`, CEverQuest_MoveMoney, OP_MoveCoin).
     - **Done:** a money button with nothing on the cursor asks how many through the quantity window
       and puts them on the cursor (A_DragItem's cell 143 + CursorMoneyType, the count across its
       bottom), with coins on it takes them onto its pile, as the character view does; changed into
       other coins only at the bank. Escape leaves them on the cursor, as it does an item
       (RemoveAttachment takes off only a button or a spell). Clicked onto a spawn they ask for a
       trade (below), and the inventory's Destroy takes them (`CInventoryWnd_DestroyHeld`,
       `EQ_PC::DestroyHeldItemOrMoney`). Coins clicked onto the ground do nothing, as in eqgame
       (`CEverQuest_LMouseUp`, 11). A quest's coins (`OP_Reward`) are done (37).
   - **[DONE]** **Bank window** (`frontend/bank_window.*`, eqgame's CBankWnd).
     - **Done:** the right button on a banker within 20 (RightClickedOnPlayer, IsOkToTransact) opens
       it with the banker's welcome, the bank slots (2000..2007, their bags as BagBank1..8), the
       bank's coins on its money buttons (coins change into others there) and the inventory with it;
       Done, Escape, the close box and walking more than 20 away (checked every 500 ms) close it
       with "Come back soon!", the inventory if it opened it, the quantity window if it was the
       bank's, and every bag window. Alt shows every slot's tooltip. Activate makes us visible
       (MakeMeVisible) and plays the bank's music (SetMusicSelection 3) until Deactivate, which
       saves (SavePC).
   - **[UNCHECKED]** **Merchant window** (`frontend/merchant_window.*`, eqgame's CMerchantWnd).
     - **Done:** the right button on a merchant asks for its shop (OP_ShopRequest), the answer opens
       it with its items (OP_ShopInventoryPacket, OP_ShopDelItem) in the scrolling slots, a click on
       any slot selects it (a yellow outline) and says its price, Buy and Sell (the quantity window
       for a stack) with eqgame's checks and messages, OP_ShopPlayerBuy and OP_ShopPlayerSell and
       their answers (the price out of the purse, the sale's coins in and the item gone), Done, the
       close box, Escape and walking away (OP_ShopEnd). The zone ending the session
       (OP_ShopEndConfirm, HandleWorldMessage's 0x4146) runs Deactivate; eqgame's runs again when
       that answers our own OP_ShopEnd (a second SavePC, the target cleared again), ours not. A
       Bazaar trader's shop (Type 0) is done (see 33). Alt+click on a slot shows its item (6000 + n)
       and doesn't select it. The right button makes us visible (MakeMeVisible) and the window plays
       the merchant's music (SetMusicSelection 6).
     - **Not checked:** checked live against the server for opening, the prices and the welcome;
       buying and selling only through their refusals (the test character has no coins or anything
       worth selling).
   - **[UNCHECKED]** **Loot window** (`frontend/loot_window.*`, eqgame's CLootWnd).
     - **Done:** the right button on a corpse in reach asks to loot it (CEverQuest_LootCorpse,
       OP_LootRequest); OP_MoneyOnCorpse's answer says why not, or gives its coins and opens the
       window kneeling, its items (OP_LootItemPacket) in LW_LootSlot0..29; a click on one onto the
       cursor, the right button into the inventory (OP_LootItem, a NO DROP item from another's
       corpse asking first), the slots locked until the zone answers; Done, the close box, Escape
       and walking away end it (OP_EndLootRequest), and the zone's answer, or the corpse gone,
       closes it. /loot (@004fb5ae) loots our target (eqstr 13201 with none). /lootnodrop sets
       whether a NO DROP item asks first (`LootNoDrop`). Dead (DeathTimer), camping and deity 20000
       don't ask; asking makes us visible (MakeMeVisible), and on a boat (`AttachedEntity`,
       `ZoneView::Vehicle`) or while the zone's answer to anything is waited on
       (`ZoneAnswerWaiting`: `DAT_007d0258`, `DAT_007d0254`) it doesn't ask.
     - **Not checked:** against a server yet (the test character hasn't killed anything of its own
       to loot).
     - **Notes:** a bag on a player's corpse is one loot slot: the zone sends only the top-level
       items (PvP looting, Loot_Request_Type 3 and 4, sends the bags' items too, each as its own
       slot) and moves a bag's contents along with it when it's looted; PvP's one set item (type 5)
       comes as any other, at slot 22. Every loot item, bags too, comes as OP_LootItemPacket
       (0x4052), which TAKP's eqgame.dll hands to `msg_send_corpse_eq_equip`; eqgame's container and
       note paths (0x4053 `msg_send_corpse_con` @004df3ab / `CLootWnd::ProcessLootContainer`
       @00426a15, 0x4056 `msg_send_corpse_notes` @004df1f5 / `processLootNotes` @004268e3) never run
       under EQMacEmu.
   - **[UNCHECKED]** **Trade and give windows** (`frontend/trade_window.*`, eqgame's CTradeWnd and
     CGiveWnd).
     - **Done:** an item or coins on the cursor clicked onto a player or NPC in reach asks to trade
       (DropItemOrMoneyOnPlayer, OP_TradeRequest), the go-ahead opens the trade window with it in
       (the give window for an NPC), someone asking opens it with OP_TradeRequestAck (or turns them
       down busy), their refusal is said; items onto the same stack or an empty slot, coins onto our
       money buttons, their items (OP_TradeItemPacket) and coins (OP_TradeCoins) shown, both names
       red until accepted (green), anything changing taking the accepts back; Trade or Give
       (OP_TradeAcceptClick), OP_FinishTrade closing it, Cancel, Escape, the close box and walking
       off cancelling (OP_CancelTrade). The zone's cancel runs Deactivate, which cancels again and
       says "You have cancelled the trade." (1450) after the zone's line, as msg_cancel_trade does.
     - **Done:** their bags' items (`ZoneSession`'s OP_TradeItemPacket, CTradeWnd's
       Add...ToHisTradeArray and DeleteItemFromHisTradeArray): a bag only into 0..7, empty; an item
       for a bag slot only while that bag's in their slot as a container; eqstr 1366 for a bogus one.
     - **Not checked:** the give window checked through the replay (an NPC's answers as the zone
       gives them); a trade with another player not yet, nor their bags' items in BagTrade9..16.
     - **Notes:** OP_TradeReset, which the zone sends as each trade ends, has no case in eqgame
       (37).
   - **[DONE]** **The right button on a spawn** (CEverQuest::RMouseUp within 500 ms,
     RightClickedOnPlayer).
     - **Done:** a corpse's loot, a banker's bank, a merchant's shop, else /consider of our target.
       A despawning merchant, banker or corpse closes its window. Our class's guildmaster asks the
       zone to train us (OP_GMTraining) and another's says eqstr 1467. A trader in the Bazaar asks
       for its shop (OP_TraderShop, see 33), and a race 141 boat for its helm (39). A merchant,
       banker, trader and our guildmaster turn auto attack off (1466). After the /consider, a
       player's inspect (`CEverQuest_doInspect`, `InspectClicked`: nothing on the cursor, /inspect
       on, deity not 20000; see 29). Use centerscreen does the same from the keyboard (ExecuteCmd
       14, `UseCenterScreen`). A spawn of race under 0x8cd with body type 11, 60, 65 or 67 gets
       neither the /consider nor the inspect (RightClickedOnPlayer's TargetType check, @00532949).
   - **[DONE]** **Guildmaster training** (`frontend/train_window.*`, CTrainWnd).
     - **Done:** msg_req_guildmaster's SetGMData and Activate, UpdateSkill's rows and CostToTrain's
       prices, the headings' sorts, Train through BitchCanTrain (`frontend/skills.*`: setskill with
       New Tanaan Crafting Mastery, GetSkillLimit2, EQ_PC_GetKunarkThreshold, EQ_PC_checkLang) and
       OP_GMTrainSkill, OP_GMEndTraining on leaving, the coin pictures as list headings, and
       OP_LevelUpdate's 5 practices.
   - **[UNCHECKED]** **Bag windows** (`frontend/containers.*`, eqgame's CContainerMgr and
     CContainerWnd).
     - **Done:** the right button on a bag opens or closes its window, laid out for its slots with
       Combine and Done under them, kept in the layout as BagInv1..8 (BagBank, BagTrade), picking up
       or swapping out a bag closes it, Escape closes them all, Alt shows every slot's tooltip, and
       Combine sends OP_TradeSkillCombine with the class and racial containers' checks, the slots
       locked until the zone answers. World containers (a forge clicked on the ground,
       msg_chest_lock): BagWorld1, named by type (OpenWorldContainer), their items from
       OP_ObjectItemPacket at 4000 + n, OP_ClearObject emptying them, Combine as slot 1000, closed
       by Done, Escape or walking off 20 (CContainerMgr::Process) with OP_ClickObjectAction, and not
       closeable with a NO DROP item in (CheckCloseable). A bag's open flag (EQ_Container::Open) is
       its window's, which the item display reads.
     - **Done:** CanGoInBag for a world container's slots: CInvSlotMgr_MoveItem's bag for 4000 on is
       pWorldItems (`Containers::World`, `GameWindowState::world_container`, `Inventory::Move`'s
       `world`): no bags in it, a quiver's and a bandolier's rules, nothing while none is open.
     - **Not checked:** CanGoInBag for a world container not checked live (a forge with a bag).
   - **[UNCHECKED]** **Equipping**.
     - **Done:** our model's armor, weapons and light follow what we have on
       (`ZoneSession::UpdateAppearance`), a flame out with our body in water (`UpdateLight`,
       `SetBodyInWater`), dual wield from the class table (`CanItemEquipInSlot`'s `HasSkill(0x16)`;
       the console client's `--move auto` too, `frontend/skills.cpp` built into it), and no slot
       clicks while casting but a bard's song (`CInvSlot::HandleLButtonUp`).
     - **Not checked:** none of these checked live.
     - **Left out:** /showhelm is Zeal's, not eqgame's: out of the base client.
   - **[UNCHECKED]** **The item on the cursor**.
     - **Done:** clicking a spawn with it (or coins) gives it to them through a trade
       (`DropItemOrMoneyOnPlayer`, below), clicking the ground drops it (item 11), and AutoInventory
       with no room drops it (AutoGenInventory: "There was no place to put that!", eqstr 12937; a NO
       DROP item stays on the cursor). Holding a slot's item to make an item hot button
       (`CInvSlot::HandleLButtonHeld`), and the right button on a slot: done for food, drink and
       alcohol (`CInvSlot_DoDrinkEatPoison`: the messages, hunger and thirst to 6000, OP_Consume and
       OP_DeleteCharge with the stack taken down here; checked live) and items' click effects
       (`SpellCast::CastItem`, OP_CastSpell gem 10 with the slot).
     - **Done:** eating and drinking for us when low (`ProcessHungerandThirst`, `AutoEat`: every 46
       s, a monk's 92 s, OP_Consume with -1, and the hunger, thirst and out-of-food messages, Innate
       Metabolism's longer wait): done, checked live ("You and your mount..." on a horse); a Bazaar
       trader neither eats nor is told. Poisons (item type 42, `CEverQues_ApplyPoison` @00545c08 and
       DoPassageOfTime's wait, `FrontEnd::ApplyPoison`, `OP_ApplyPoison` and its answer @004e1778).
     - **Done:** drunkenness counts in the stats, to-hit, defense and languages, and keeps us in
       first person past 69. It comes with the profile (4968), a point wears off every 6 s
       (`FrontEnd::DrunkPassageOfTime`), from 40 we stagger (`PlayerMovement::SetDrunkMovement`,
       `DrunkNudge`) in the drugged room's sound, and death zeroes it. A charge or stack count the
       zone takes (`OP_DeleteCharge` from the zone) is done (37).
     - **Done:** notes and books are read (EQ_Note::SendTextRequestMsg's OP_ReadBook; CNoteWnd's
       SetNote, checked live; CBookWnd's pages, buttons and keys in `frontend/book_window.*`,
       checked through the preview with a zone's book text; its keys are Shift with Left and Right
       while the window itself has the focus, which its Activate gives it, and they go on to their
       commands after it, and the note window's are its page keys, see below).
     - **Done:** books' lines break as DrawFormattedText's wrapping (eqgfx's
       `renderTextWithWordWrap`) does: the glyphs' advances, a space reaching the right edge
       (`BookWindow::Fits`).
     - **Not checked:** books' lines' fit against the TAKP client on Windows (the preview draws
       Liberation Sans, with Arial's widths, when it finds it). Items' click effects not checked
       live, the test characters have none.
       Poisons not checked live (no test character has a poison). The stagger is checked by driving
       `PlayerMovement` in a zone, not live.
     - **Notes:** Alcohol Tolerance's skill-up is the zone's (`EQ_PC_CheckSkillImprove` is empty in
       eqgame).
   - **[UNCHECKED]** **Item display** (`frontend/item_display.*`, eqgame's SetItem text with
     spells_en.txt's spell names).
     - **Done:** alt+click or the right button held on an inventory slot shows its item; letting the
       right button go closes it. A link clicked in the chat shows its item (the zone's
       OP_ItemLinkResponse), and clicking the icon links the item in the chat line
       (`CItemDisplayWnd::WndNotification`; so does Shift+click on a slot while typing, our own).
       Any slot's item shows (loot, trade, merchant, bag and world container slots: checked on
       replay, `frontend_preview ... itemdisplay`), a bag says OPEN while its window's up, and FV's
       always-no-drop ids are `Inventory::IsSpecialNoDrop` (in `CanDrop`, here and everywhere). Its
       page keys (`ScrollPageKey`, `CItemDisplayWnd::HandleKeyboardMsg` @00425d69): with the window
       itself having the keys (`WindowManager::HasKeys`: a press on its title bar or border, not on
       the description, which takes them itself), Shift with neither Ctrl nor Alt and Page Up or
       Page Down scroll ItemDescription 40 pixels (checked on replay, `frontend_preview ...
       itemdisplay`); the note window's (`CNoteWnd`'s @00429691) scroll its Note 98.
       With `EnhancedItemInfo` (ours, SINGLE PLAYER only, after Zeal's, `frontend/item_info.*`,
       `frontend/spell_texts.*`): value, ratio, a scroll's class levels and what spells and
       effects do (README's Single player only).
     - **Not checked:** the enhanced text on Windows, in a SINGLE PLAYER game and not on another
       server, and against real items from a zone.
     - **Notes:** WndNotification links only an item whose +0xdc (EQMacEmu's `avatar_level`) is 0;
       the server's `MacItem` zeroes the struct and never sets it, so it always links.
   - **[UNCHECKED]** **Skills window**.
     - **Done:** the skills HasSkill gives us and our languages, listed as CSkillsWnd::Activate
       lists them, with their ranks (UpdateSkill: 254's "LEVEL: %1", 255 as HasSkill's value), kept
       up to date by OP_SkillUpdate. A press on a row selects it (CListWnd's own), none selected as
       it opens (UpdateAll's DeleteAll).
     - **Not checked:** a racial skill live (the test characters are human).
   - **[UNCHECKED]** **Spellbook and spell gems** (`frontend/spell_book.*`, eqgame's CSpellBookWnd
     and CCastSpellWnd).
     - **Done:** the gems' window is up for casters only, as `IsSpellcaster` says (reported: warriors,
       monks and rogues had it).
     - **Done:** the book opens from the gems' book button or /book (casters only, sitting us down),
       pages and page keys, a scroll on the cursor scribed into an empty slot, a book spell dragged
       onto an empty gem and memorized, a gem right clicked to forget it, two slots right clicked to
       swap them, Delete and the confirmation dialog to delete a deletable spell, with the scribe
       and memorize timers and gauges (EQTypes 9, 10) and the zone's answers (OP_MemorizeSpell,
       OP_SwapSpell, OP_DeleteSpell; a replay answers them as the zone would). The gems show their
       icons in their target type's color, dimmed until the spell can be cast.
     - **Done:** casting from the gems (`frontend/spell_cast.*`, EQ_Character::CastSpell): a gem's
       left click or /cast n, CastSpell's checks and their messages (standing, already casting,
       level, line of sight, mana, the target, its range and body type), OP_CastSpell, the casting
       window (EQType 7) and the zone's answers (OP_MemorizeSpell 3's recast and recovery,
       OP_ManaChange ending the cast, OP_TokenText's fizzles and interrupts), with the gems dim
       while anything's cast or recovering; a bard's song stops on a gem click (an empty
       OP_ManaChange). Others' fizzles, interrupts and regains are told (OP_SpellTextMessage,
       OP_SpellTextMessageStringID, by the spell filters); our own interrupt (StopSpellCast 1,
       msg_stat_change's SpawnAppearance 0x12 of 0 on us) tells us and the zone; divine aura (174)
       and being stunned (175, OP_Stun) stop a cast. The cast time has the AAs' and the focus's
       modifiers and the range the focus's (`frontend/spell_focus.*`: GetFocusCastingTimeModifier,
       GetFocusRangeModifier, GetFocusItem, GetFocusEffect, DoesSpellMatchFocusFilters; "Your %1
       shimmers briefly.", 12444), as has the spell info display's "Your Cast Time" (3106). Lay on
       Hands and Harm Touch cast as gem 9 (`SpellCast::CastAbility`, UseSkill's 'k' and 'i', their
       recast by AltAdvManager_AdjustSpellRecastTimeByClassAbility). Opening the book turns auto
       attack off (12371) even on a horse, a bard's AA 0x7b doubles memorizing, and every window's
       wait for the zone stops a gem's cast, memorizing, scribing and forgetting (`SpellCast::Busy`,
       its host's `others_busy` and `others_waiting`).
     - **Done:** CastSpell's first check, `CEverQuest_IsOkToTransact` (12440, nothing said for an
       item's; `SpellCast::Distracted`): no gem, ability or item cast on a ship, a launch or the
       ghost ship, nor with a merchant, bank, trade, loot, trainer, bazaar or world container window
       up. Checked live with a merchant and on replays of a ship (`... boats`, verify's `casts`).
     - **Done:** CastSpell ending our invisibility (the SPA 94, 12, 28 and 29 buffs, VisibilityState
       0), hiding and sneaking (`CEverQuest_CancelSneakHide`) once past the standing, divine aura and
       stun checks, for a gem, an ability and an item (`Abilities::CastEndsInvisibility`). Checked
       live (an invisibility buff, hiding, sneaking) and on a replay (`... spells`).
     - **Done:** CastSpell's checks for Modulation (1502) and Mystical Transvergance (2716): 263 when
       their first effect's base would take all our HpMax, 236 within 300 s of the last
       (`SpellCast::Modulated`, the profile's `LastModulated`). Checked live with both rods.
     - **Not checked:** the book's auto attack, the bard's AA 0x7b and the windows' waits: none
       checked live.
     - **Left out:** spellsets and memorizing a whole page are later eras (the default UI's "Mem.
       This Page" buttons are zero-sized and eqgame ignores them).
     - **Notes:** fizzles and channeling are the zone's (eqgame's `SpellFizzled` and
       `CastingRequirementsMet` run only offline, see GameLogic.md's Spells). A bard's song
       interrupted by a hit is only `ApplyDamage`'s, which needs an attacker and so never runs
       online (the zone's).
   - **[UNCHECKED]** **Our own stance**.
     - **Done:** /sit, /stand and the Actions window's Sit and Stand (EQPlayer::ChangeStance), our
       model sitting down (P02) and getting up. Sitting, nothing moves us and Space doesn't jump
       (ProcessControls takes the movement keys only standing or crouching), nor does the right
       button turn us (the left still circles the chase camera); forward stands us up (and closes
       the book) and we move off at once, getting up playing out all the same. In first person the
       view goes down and up with our head. Kneeling (105: P05, up by P05 backwards) and lying (115,
       feign death: D05 held, up by P02 backwards) are ChangeStance's too, and nothing but standing
       or crouching moves us. Being stunned (`OP_Stun`) and knocked out are done (24). Our model's
       idle and fidget (`CDisplay::ProcessAnimation`: P01 and O01 standing, P07 and O03 once sat
       down, a fidget once a second one time in four, none with auto attack on, which goes for every
       spawn), the 6 s tick's mana (`EQ_Character::DoMeditation`, `IsCharacterMeditating`:
       `FrontEnd::DoMeditation`), Duck (ExecuteCmd 10: `ZoneView::Duck`, `StandUp`; crouch walking,
       L06, at half the walk speed, a jump standing us up, a wind-up backed out of leaving us ducked) and the
       body's tilt (`CDisplay_SetPlayerPitchType`'s types and eqgfx's
       `updateActorOrientationAfterCollision`: `SurfacePitchType`, `SurfaceTilt`, for us and every
       spawn) are done, and a spawn first seen lying holds D05 (`SpawnActor::Animate`). The zone
       freezing us (a charm's `OP_FreezeClientControl`, `OP_UnfreezeClientControl` and
       `OP_ReturnClientControl`) is done (37).
     - **Done:** first person while a swing plays or we ride: the camera at our head bone and our own
       body in view, as `DoCamAi`'s (`ZoneView::PlaceHeadCamera`). Checked with `scene_preview
       --first-person --act`.
     - **Done:** mouse look with the picture stretched over the window no longer drifts left or up a
       pixel a move (`HeldCursor`).
     - **Not checked:** both, live on Windows.
     - **Done:** the mouse's turn shuffles as the keys' does, for the others too (`MouseTurnSpeed`); walking or running goes on in the legs
       under a cast or a swing (`PlayAnimationTrack2`: `ZoneView::MoveLegs`, `SpawnActor::MoveLegs`
       for other humanoids), and moving cuts an emote short (`isKeyEventValid`).
     - **Not checked:** those three and crouch walking, live on Windows, and our mouse turn seen from
       a second client.
     - **Done:** `PlayAnimationTrack2`'s say over what plays, for us and every spawn
       (`render::TakesOverTrack`, `isKeyEventValid`): a jump plays out on landing (a dwarf's roll
       whole), and a swing, a cast or a jump isn't cut by the next action; a swing refused waits for
       the next idle (`ActorInfo`+0x19c+8, `render::DeferAnimation`; `ZoneSpawn::actions` keeps two
       that come in one frame). Every new track fades in over 100 ms (`t3dDagFadeToNewTrack`:
       `render::SkeletonFade`, `SpawnActor::Layers`, `ZoneView::MyLayers`). What plays once ends,
       and is held, on its last frame (`t3dUpdateAnimationCycle`: `CharacterModel::AnimationOnceMs`),
       sitting down plays out before the sitting idle, and stopping a run walks a frame (`MovePlayer`'s
       0.2) and the idle, arms up (`P01`), takes over at once, as the real client does. Checked with `scene_preview --player 1 0 ... --walk --jump /
       --release / --sit / --stand --act`.
     - **Not checked:** those live on Windows, and spawns' double attacks against a server.
     - **Done:** `ProcessAnimation`'s own picks at its priorities through the same test
       (`ZoneView::ChooseAnimation`, `SpawnActor::ProcessAnimation` and `Play`): the idle waits for a
       run, a walk, a shuffle, a fidget or sitting down to go round; idles, the shuffle and the crouch
       walk start over each round, faded; a walk's or run's steps only when its pick is taken.
       Checked with `scene_preview --player 8 0 ... --walk --release / --stand --turn`, and
       `--char ... --idle` for fidgets.
     - **Not checked:** that, live on Windows.
     - **To do:** the fade's legs: under a cast eqgame leaves the leg bones' walk alone, where ours
       mixes them from the held pose too. Why the real client's idle takes over a walk or a run at once
       where the decompile's priority 0 waits for the track to go round (`t3dGetDagNumCycles`): ours
       lets it (`render::TakesOverTrack`) without knowing what does. The horse's riding animations (74, 78) go through
       `TakesOverTrack` in eqgame (priority 0 waits); ours are taken at once.
   - **[UNCHECKED]** **Hotbuttons** (`frontend/game_windows.*`).
     - **Done:** the Actions window's buttons and socials go on them and come off by holding them,
       and they're kept in `<char>_<server>.ini`. Clicked or by key (Hot1..10) they do what their
       button does: Attack, Range, the combat skills and the abilities (CHotButtonWnd::DoHotButton),
       AA abilities (28) and the pet window's buttons ("Pet <text>", 30), and they're checked while
       they aren't ready (OnProcessFrame: Attack and Range by __RangeAttackReady, a skill by its
       timer, an AA ability by IsAbilityReady). Items and spells go on them too: an inventory slot
       held (CInvSlot::HandleLButtonHeld, type 8: its InvSlot shown over the button, used as a right
       click on the slot, DoHotButtonRightClick), a gem held (CCastSpellWnd's 0x16, type 9: its gem
       shown, a gem click, a right click forgets it) and the gems' book button (type 5, 10: the
       book). DoHotButton refuses without control of ourselves (stance 102) or while the zone's
       answer is waited on (12084). A combat skill's or ability's right click opens the skill select
       window for its button (SelectSkillForCombatBtn, SelectSkillForAbilityBtn), and a spell's gem
       held shows its spell (WndNotification's 0x17, 0x19).
     - **Done:** an item hot button's count on the cursor (CCursorAttachment::Activate's fifth
       argument, from CInvSlot::HandleLButtonHeld and CHotButtonWnd::WndNotification: the stack's
       count as it went on, `GameWindowState::cursor_count`).
     - **Not checked:** the count drawn for a stack's hot button (the replay's slot 22 has none).
   - **[DONE]** **Socials**.
     - **Done:** defaults, the editor with the edit boxes' caret and selection (1), running them
       with `/pause`, `[Socials]`; eqgame has no Tab between the boxes. (A social's lines, like a
       hot button's, go by the main chat window's channel and language.)
   - **[DONE]** **Compass** (`frontend/compass.*`, eqgame's CCompassWnd).
     - **Done:** the strips slide by our heading, and the needle wanders with a Sense Heading under
       200, and Toggle Compass (Alt+D) opens and closes it, and using Sense Heading points it true
       for 5 s (CCompassWnd::SenseHeading).
   - **[UNCHECKED]** **Selector bar** (`SelectorToggles` in `frontend/frontend.cpp`).
     - **Done:** its buttons run their commands as their keys do (`CSelectorWnd::WndNotification`
       @00432245: `ExecuteCmd(id, 1, 0)` with the constructor's 0x5d, 0x61, 0xc, 0x66, 0x65, 0x67,
       0x5f, 0x5e and 0x68), then bring the selector to the top.
     - **Done:** Bots and Quest Journal buttons (ours, SINGLE PLAYER only: `frontend/selector_extras.*`), in every
       installed skin's layout; clicked in the zone with `verify`.
     - **Not checked:** the two on Windows, in a real SINGLE PLAYER game; by a click on Help or on Inventory while busy (the preview clicks Inventory
       and Actions).
3. **[UNCHECKED]** **A real chat window** (`frontend/chat_window.*`, `chat_text.*`,
   `chat_commands.cpp`).
   - **[UNCHECKED]** **More chat windows and the channel map** (`frontend/chat_manager.*`,
     `chat_menus.cpp`).
     - **Done:** `CChatManager` @004100e2, `CreateChatWindow`, `FreeChatWindow` on a close, the
       channel map and `ProcessChatMessage` by `GetChatWindowIndexFromChannelID`, the active and
       locked windows, each window's default channel, tell target and language, [ChatManager] in the
       UI ini; the right-click menu, `InitContextMenu` @0041179c, `UpdateContextMenus` @00412f9b and
       `UpdateTellMenus` @00413439, with its picks from `CChatWindow::WndNotification`; Rename
       Window through `CTextEntryWnd`, `frontend/text_entry.*`. The Chat Channel submenus (Filters'
       0x70.., Channel's 0xcf..) list the chat server's channels by name (35), disabled without a
       connection or with none; a window on channel 19 types `"#<channel> <text>"` to /chat.
     - **Not checked:** the Chat Channel submenus and a chat channel window's typing on Windows.
     - **Notes:** the language menu's ids and /language number the languages we know by their place
       in that list, and the window keeps that place; what's sent is that place's language
       (`CEverQuest_GetCurrentLanguage`), as eqgame does.
   - **[DONE]** **The chat font size and Page up and down**.
     - **Done:** the chat font size (`ChatWindow::SetFont`: `CChatWindow::SetChatFont`'s 0..6, from
       /chatfontsize @004fdb25 on the active window, 13270 otherwise; [ChatManager]
       ChatWindow<n>_FontStyle in the UI ini; the main window starts at 3), and Page up and down
       (ExecuteCmd 0x55, 0x56: `ScrollChatWindowUp` and `Down`, a page of the output's height less
       8), in pixels as the STML box keeps them (5).
   - **[DONE]** **Languages** (`frontend/babel.*`).
     - **Done:** `SpeakBabel` by the speaker's skill at +0x86 and the bad word filter, `BadWord`'s
       list, then `HearBabel` by ours when OP_LogServer's Gibberish is set, for channels but 6 and
       14, not as a GM; /language @004fd44a; what we send in `CEverQuest_GetCurrentLanguage`'s
       language with our skill less Drunkness / 4.
     - **Done:** OP_Emote's (0x4015) SpeakBabel in language 0 with skill 100: the bad word filter.
     - **Notes:** `msg_npc_say_text`'s HearBabel (@004e07b9) is MSG_NPC_SAY_TEXT's (0x425e), which
       EQMacEmu never sends (37): an NPC's lines come as OP_ChannelMessage, through HearBabel above.
     - **Notes:** the third SpeakBabel caller, 0x4243's (the same language 0 and skill 100), is a
       packet EQMacEmu never sends (37).
   - **[DONE]** **`CEverquest_InterpretCmd`** (@0054572f).
     - **Notes:** it looks a word up twice, first by each command's localized name (the table's
       second pointer, null in the exe as it ships) and then its own: nothing to do in English. A
       line starting with `;` is /chat's (35), where ours says it.
   - **[UNCHECKED]** **The MOTD as we enter** (`WorldSession::TakeEnteringMotd`).
     - **Done:** `DoMainLoop`'s 12359 after "You have entered %1.", once after character select.
       "You have entered %1." itself through eqstr 12357 with the zone's long name, color 0x111.
     - **Done:** before it, 12358 "You are no longer in a PvP immunity zone." (color 13) on a server
       of type 4 (`DAT_00799758`), under level 6, outside a newbie zone (`EQWorldData::IsNewbieZone`
       @00523f15, `NewbieZone` in `core/zone_names.*`: AddZone's flag 2).
     - **Done:** /motd keeps the last `OP_MOTD`'s text after zoning, as the TAKP client does
       (checked live on the local server).
     - **Notes:** the decompile's 0x41dd (@004ee430) reads as copying the emptied entering MOTD to
       /motd's text (`DAT_0079998a`) on the second one (EQMacEmu sends one with every zone), but the
       real client keeps the text; why isn't known.
     - **Not checked:** the PvP line live (the local server's ruleset isn't 4).
   - **[DONE]** **`%R` in a string** (`orderedStringExpansion` @004f7ea2, `EqStr::Expand`,
     `EqStr::Resolve`).
     - **Done:** English's four rules (`GrammarRulesClass::Resolve` @0054bf5c), arguments expanded in
       their turn, and a string within itself emptying the line. Checked by `parser_tests`.
     - **Left out:** the Korean, French and German rules, for those clients.
   - **[OUT]** **The commands that still say they aren't supported**: each is left out (35's
     Notes).
   - **[UNCHECKED]** **/who and /follow**.
     - **Done:** /who (CEverQuest::Who: this zone's players filtered by class, race, levels, GM,
       LFG, guild or name, and our corpses, in the spawn list's order: pinstSpawnList from its head,
       newest first by `ZoneSpawn::created`, us last; `all` through OP_WhoAllRequest and
       msg_who_response's lines), /whotarget, the Who key and button, and /follow (FollowPlayerAI's
       turning, running, walking and stopping, TurnOffAutoFollow on Move back, the turn keys and
       being rooted; on a horse it's the horse that follows, stopping dead, and a rider is followed
       on the saddle; across the ground, seen from them to us; checked live riding and on foot), and
       /who all friends (29).
     - **Not checked:** /who's order with other players in the zone. /follow of someone riding, and
       a root ending it, live.
   - **[DONE]** **DoPercentConvert** (@00538110, `FrontEnd::PercentConvert`).
     - **Done:** %t, %m, %s, %o, %p and %r at a line's start or after a space or apostrophe, eleven
       at most (then '@'), on every line printed (`ChatOut`, as print_chat_dsp_chat) and on what's
       said, told, sent to a channel, emoted and sent by socials (SendNewText, CEverQuest::Emote,
       send_social).
     - **Done:** `stripName`'s and `trimName`'s `ConvertNameToLocal` (`core/spawn_names.*`: the pets',
       mounts' and corpses' names in the client's words), and the lines printed through `AddZoneLog`.
   - **[UNCHECKED]** **The commands in `chat_commands.cpp`**.
     - **Done:** /consider (OP_Consider, PrintConsiderAssessment's text and con color), /time
       (Norrath's date as EQWorldData::AdvanceTime carries it on, and Earth's), /played (with the
       alarm's time left, 34), /motd, /afk, /anonymous, /assist (OP_Assist; the answer becomes our
       target), /random (OP_RandomReq and OP_RandomReply), /lootnodrop, /fastdrop, and the 88
       socials (CEverQuest_send_social: OP_Emote, OP_Animation and our echo). /afk's answer to a
       tell goes in CEverQuest_GetCurrentLanguage's language with our skill in it whole, not less
       Drunkness / 4 (`ZoneSession::SendChannel`'s `drunk`), and /consider's deity rule lets us off
       as a GM (NotOnSameDeity's GM check is on its second spawn, us here, at EQPlayer+0x109,
       IsGameMaster). /afk also sends the chat server ";afk on silent" or ";afk off silent"
       (`ChatServerMessage`, 35).
     - **Done:** allowslashcommand whole (`FrontEnd::AllowSlashCommand`: frozen, casting, and the
       merchant, loot, trade and bank windows, 12084) for the twelve commands that ask it and the
       spellbook and sit keys; checked live at a merchant. Socials' 60 is across the ground.
       DAT_007985f1 is a GM's silence (MSG_SILENCE_SET and MSG_SILENCE_CLEAR, 0x4079 and 0x40c7,
       `ZoneSession::Silenced`): socials, emotes, tells and every channel stop; checked on replay
       (`frontend_preview ... slash`), as EQMacEmu never sends them.
     - **Done:** do_say (@004f8172) and do_hail (@004f7ddd) name their target only when CastRay sees
       it (`FrontEnd::SeesTarget`), hail names nobody in its packet, and do_say's NPC line isn't echoed
       under SPA 0x4b. Checked live in and out of sight.
     - **Done:** under SPA 0x4b (Voice Graft) a say to our targeted pet is sent in its name
       (SendNewText @00538a4f, `ZoneSession::SendChannel`'s `sender`).
     - **Not checked:** the sender and the echo under SPA 0x4b, live.
4. **[UNCHECKED]** **Cursor and dragging.** EQ's own cursors. (An item on the cursor follows it:
   `DrawCursorAttachment`.)
   - **[UNCHECKED]** **Tooltips** (`WindowManager::DrawTooltip`, eqgame's DrawWindows and
     DrawTooltipAtPoint).
     - **Done:** after the mouse rests 500 ms, the control under it shows its tooltip, its
       TooltipReference or what its window sets: an inventory slot's item name (an empty worn slot's
       name), a spell gem's "1) Spell", and Alt held shows every gem's (DrawSpellButtonTooltips).
       The buff window's: the spell's name. The key bound to a button after its text
       (`CXWnd::SetKeyTooltip`, `FrontEnd::KeyMapUpdated`).
     - **Done:** FindWnd's other hit codes' help texts: the close box's 6612 (GetHelpTextString),
       the minimize box's 6614 or, minimized, 6613 (GetHelpTextFromStringTable,
       GetNoHelpTextString), in the system font. The world container's slots show their items' names
       as every bag window's do.
     - **Not checked:** the close and minimize boxes' help texts on a replay or on Windows.
5. **[DONE]** **Options window** (`frontend/options_window.*`).
   - **[DONE]** **The pages.**
     - **Done:** the Keyboard page (COptionsWnd's keyboard page; see 6), with a combo box
       (CComboWnd) in `frontend/sidl.*`, and the Colors page (ColorPageWndNotification, SaveColors,
       RestoreDefaultColors, into Gnomebrew.ini's `[TextColors]`; /usercolor (@004fe3a2) sets,
       resets and lists them from the chat line), the Filters page (SyncChatPage,
       ChatPageWndNotification: the /filter switches, sent and kept), and the General page
       (SyncGeneralPage, GeneralPageWndNotification: Fast Item Destroy, Autosplit, Anonymous,
       Roleplaying, Allow trading with, Receive Guild Invites (msg_invite_guild reads it), Fast
       Drop, the music and sound volumes, kept in Gnomebrew.ini; Load UI Skin, 34). The Display page
       (SyncDisplayPage, DisplayPageWndNotification, DisplayPageOnProcessFrame: names, sky,
       particles, clip plane, the windows' global fades, Video Modes and Level of Detail, 14); Gamma
       does nothing, as in eqgame windowed. The Mouse page (SyncMousePage, MousePageWndNotification:
       Invert Y Axis, Look Spring, Mouse Look and the sensitivity; `frontend_preview ... mouse`).
       The reverb's drugged room (23) while drunk at 40 and over (2). The Keyboard page lists
       every command plainly, as eqgame's: its only commands not done, Toggle voice input (77) and
       Toggle Music Player Window (110), are left out (6, 34).
   - **[DONE]** **Combo boxes.**
     - **Done:** a combo box's list that's down takes any press (CXWndManager's 0x34): off it, the
       list goes and the press goes no further. Its list draws the choice on the select color and
       the row under the mouse in the hover color (style 0x10000), CListWnd's or
       CComboWnd::SetColors' (white, yellow and gray on every options page's combo box). A list
       ListHeight cuts short (InsertChoice's CListWnd style 1: half a line and a line a choice past
       it) has the DrawTemplate's scrollbar (`SidlWindow::ComboScrolls`, `ComboListView`,
       `Control::list_scroll`): arrows, gutter, thumb, held and wheel as other scrollbars, the
       list staying down, the rows from its position; it keeps its place while put away (the
       CListWnd isn't remade; HandleLButtonDown only shows it). `frontend_preview ... options`
       gives the keyboard page's combo box 30 more choices. The box's own text in SetColors' text
       color (CComboWnd+0x68, our `row_color`; white from the constructor), grey disabled.
   - **[DONE]** **Scrollbars**, as eqgame's, all in pixels (`SidlWindow::ScrollBy`, `ScrollHeld`,
     `OnWheel`; `scroll_pos` is VScrollPos).
     - **Done:** an arrow steps 2 (adjustScrollPosition @005744d0, OnVScroll 0 and 2), the gutter a
       page of the client area's height (5, 6), and ProcessWindowTransitions (@005a07d0) does it
       again every frame while the part's still pressed under the mouse; a wheel notch is twelve
       steps, 24 pixels (CXWnd::HandleWheelMove @00574ec0). Each kind keeps its range in pixels:
       STML boxes and the chat (UpdateVerticalScrollPosition @005869c0), lists
       (CalculateVerticalScrollBarRange @0057b8f0, GetItemRect, the rows from the first one not
       wholly scrolled off, cut under the header), multi-line edit boxes and scrolling pages.
   - **[DONE]** **List rows.**
     - **Done:** lists draw the row under the cursor yellow and the selected one on their selection
       color (CListWnd::DrawItem, DrawLine; red, or SetColors' gray in the train, skills and skills
       select windows). The context menus' disabled lines and their submenus opening under the
       mouse (`WindowManager::MenuMouse`).
     - **Notes:** the rest of CListWnd's row handling never comes up in eqgame: only
       CContextMenu::AddMenuItem and EnableMenuItem call EnableLine, so every other list's lines
       are enabled (IsLineEnabled); no list gets style 0x20000, so HandleListItemClick's
       multiselect (ToggleSel, ExtendSel) never runs; and of the windows DrawItem sends its
       mouse-over notification (0x14) to, only CContextMenuManager::WndNotification acts on it.
6. **[DONE]** **A configurable keymap** (`frontend/key_map.*`).
   - **Done:** eqgame's two maps, `default_key_bindings` with W A S D, `ProcessMovementKeys`,
     `ProcessKeyUp`, ExecuteCmd's typed-character rule, `[KeyMaps]` in Gnomebrew.ini as
     `_writeKeyMapToIni` writes eqclient.ini's; `InputEvent::scan` carries the DirectInput code.
     Target nearest PC and NPC (CDisplay::GetNearestPlayerInView, 500 units from the camera,
     `FrontEnd::NearestInView` over `ZoneView::SpawnsInView`), our Cycle nearest target on Tab
     (Zeal's CycleTarget, command 213), Toggle last two targets (ExecuteCmd 63) on no key, Cycle
     reply forward and back (ExecuteCmd 60, 61, CycleNamesInTellList, AddNameToTellList's 50 names).
     Target myself a second time takes our pet (ExecuteCmd 22: the first spawn of ours not a
     temporary pet, Spawn_Struct's temporaryPet, in pinstSpawnList's order: the newest by
     `ZoneSpawn::created`, as EQPlayer::EQPlayer puts each at its head). Cycle nearest target passes
     over a horse a player rides (Zeal's is_a_mount); it and Target nearest PC and NPC go by
     CDisplay_IsInvisible (`FrontEnd::InvisibleToMe`: CanISeeInvis' SPA 13 with the worn items', a
     GM's VisibilityState). Send tell, Reply, Send tell to target and Command mode say and emote
     (ExecuteCmd 13, 59, 100, 87, 88; `FrontEnd::OpenChatLine`) open the chat line with `/tell `,
     `/tell <name> ` (`;tell` for a name with a dot), `/rtarget <name> ` (Cycle reply's name; eqstr
     12364 and 12365 with no tells), `'` and `:`, without the key's own character after it; so do
     ExecuteCmd 0x81 and 0x82, `;` and `/` (default_key_bindings' ; and / keys; not on the keyboard
     page nor in __BindList, so not in the ini). Toggle mouse look, Use centerscreen
     (`FrontEnd::UseCenterScreen`, `LeftClickedOnPlayer`, `ClickedSwitch`) and Center view
     (`ZoneView::CenterView`) (ExecuteCmd 7, 14, 17), and Toggle netstat (30;
     `frontend/net_status.*`) and Clip plane in and out (75, 76). Zoom in and out held move the
     chase camera 2 units a frame unit (ProcessControls; no nearer than our ModelHeightOffset,
     DoCamAi's 2..200), and Look up and down held pitch faster each frame, to 12 EQ units a frame
     unit, the player's Pitch to 128 either way (ProcessControls, procMouse; `ZoneView::ClampPitch`,
     the camera itself no further than straight up or down). Toggle UI Display (0x15, __ScreenMode 2
     and 3) hides the windows and the cursor (DoMainLoop's DrawWindows and DrawCursor), the hidden
     windows still taking the mouse and the world only in mouse look, until it's pressed again or a
     zone is entered; the mouse look check is our right button held. (106, the video modes window,
     is done: 34.) The buttons' key tooltips
     (CDisplay_KeyMapUpdated: `FrontEnd::KeyMapUpdated`, `SetKeyTooltip`). Character select's
     explore mode runs every key bound through ExecuteCmd (ProcessNewUICharacterSelectKeys'
     ProcessMovementKeys; `FrontEnd::ExploreCommand`): the moves, Autorun, Jump, Run/walk, Look up
     and down (to 90 degrees), Center view, the zoom keys held, F9's view, Toggle mouse look, the
     clip plane and a screenshot; the rest find no window, target or chat line before InitGameUI and
     do nothing.
   - **Left out:** ExecuteCmd's (@0054050c) commands not done (the page's "No"): 77, voice input
     (`InitializeVoiceRecognition` @0055785c; with /voice, /microphone and /vrdelay), and 110, the
     music player window (34): left out (README's Custom changes, Left out). Old UI only: 81..84,
     62, 89 and 96 (46). ExecuteCmd's numbers no key reaches (none in __BindList or
     default_key_bindings), only the voice commands
     (handleKeyCommand): 198 and 199, the strafe keys' state (DAT_007ce364, DAT_007ce368;
     strafing by key is Zeal's), and 209, the target's name onto the old UI's chat buffer
     (`"%s %s"`); 205 is Backspace held in the old UI's chat line (ProcessControls deletes from
     that buffer). (200 Escape, 202 quit and 206 the chat line's Enter are ours by other roads.)
   - **Left out:** ExecuteCmd 119, Toggle petition (G for a GM, default_key_bindings' new UI
     ones), and Send tell's `"<eqstr 13974> <petitioner> "` for a GM with a petition checked out
     (CPetitionQWnd::GetCurrentPetitionersName): both need CPetitionQWnd, and TAKP's UI files have
     no PetitionQWindow (only its place in defaults.ini), so eqgame can't make it either (36).
   - **Notes:** the netstat card and the debug menu's (ours) both sit at the top left; that's
     fine as it is.
7. **[OUT]** **Map window.**
   - **Left out:** not eqgame's: the in-game map is Zeal's, so it stays out of the base client for
     now.
8. **[DONE]** **Loading screen** (`frontend/loading_screen.*`, eqgame's `EQ_LoadingS`,
   `CEverQuest_DoLoadScreenProgressBar`).
   - **Done:** the newest expansion's picture (`eqpload.bmp`), the bar, its lines ("Loading
     Character Equipment Files...") and the jokes, up whenever a zone loads (ours: entering the
     world and every zone line), the bar following the zone's load (`ZoneScene::Load`), no input
     meanwhile. The startup one after server select (CEverQuest::DoLogin: `CDisplay::InitDDraw`'s
     `DoLoadScreen(0)`, then `CDisplay::InitWorld`'s global files with its bar;
     `FrontEnd::EnterWorldLoading`, `Screen::Loading`): `render::CharacterModels::Open` on a
     thread, once a session (camping and character creation keep them; the start screen lets
     them go), then character select. Entering the world it comes up as the world gives the
     zone's address, as eqgame's `DoLoadScreen(1)` does once StartNetworkGame returns.
   - **Notes:** eqgame's character select stays as last drawn while it waits for the zone's
     address (StartNetworkGame's GameState 3 loop). A joke holds its 3 seconds across loading
     screens (DAT_0063b334, DAT_0063b338 aren't EQ_LoadingS's), so a zone entered soon after the
     startup screen's joke shows no line until it runs out.
23. **[UNCHECKED]** **Character select** (`frontend/frontend.cpp`, `frontend/charselect_view.*`,
    eqgame's CCharacterSelect and CEverQuest::DoCharacterSelection @0053b9cf).
    - **Done:** explore mode (`EnterExplorationMode`, `LeaveExplorationMode`, `ExploreModeWindow`,
      the other characters round us, walking through `PlayerMovement`, F9's first person and chase
      camera, a click on one selecting it, Enter and Esc), Delete's eqstr 10019 in the confirmation
      dialog with the buttons off while it's up and the option file deleted, Up and Down wrapping
      round, eqstr 1947 on empty slots, eqstr 1954 back from an unavailable zone, "Newbie" with
      nobody selected, the user light and the room's hour lighting the scene with the race's
      infravision or ultravision, load2's switches with their particle effects (type 53, `CRATEG`:
      `CharacterSelectView::UpdateSwitches`), and the old load zone's places. Explore mode's
      others hold their torches' flames, and the wheel zooms its camera (ours). Character creation's
      messages are the confirmation dialog, the face picker cycles a Luclin model's hair, beard,
      eyes and woad (`CFacePick::CycleThroughFHEB`), sent in `OP_CharacterCreate`, and the random
      features are rolled for the new race (ours).
    - **Done:** explore mode's character runs `CDisplay::ProcessAnimation` as `MovePlayer` calls it
      (`SpawnActor` driven by `PlayerMovement`, a jump played out as `ZoneView` plays ours): the
      shuffle turning on the spot, a standing jump's crouch, swimming,
      fidgets, walking backwards; its `CDisplay_PlayAnimationSound` sounds (footsteps), landings and
      water sounds (`ActorSound`), heard from the camera; a click on a door with nobody there uses it
      (`CEverQuest_ClickedSwitch`, `EQSwitch::UseSwitch` with `GameState` 1: `ZoneDoors::UseHere`),
      with its sounds. Checked with `scene_preview --char ... --explore` (load2's door in the
      rogue's room).
    - **Done:** character creation's close-up is `CDisplay_SetCCreateCamera`'s table for the model
      shown, a Luclin one's or an old one's, its height over the eye (`FacePick::CloseUpCamera`,
      shared with /facepick, whose height `DoCamAi` keeps 0..30 in the game as eqgame does), and on
      the hair `DoNewCharacterCreation`'s `SetCCreateCamera(2)`: the lens at 70, the hair's distance,
      round the head. Checked with `scene_preview --close-up`.
    - **Done:** `CExploreModeWnd::Activate`'s `CXWnd::Bottom` (@00574a40) on EXW_ExploreModeWindow3:
      the hint box to the screen's bottom left corner each time explore mode opens
      (`FrontEnd::EnterExplorationMode`; `parser_tests` checks the move on the default skin), drawn whole
      though its window's smaller; and both mouse buttons running forward there.
    - **Done:** `Render_MinWorld` on every character there: each a `SpawnActor` (`MovePlayer`'s
      `ProcessAnimation`: the idle, a fidget one time in four each second) and an `ActorSound`, with
      `DoClassRandomAnimation`'s picks handed to it as an `OP_Animation` for all but an exploring us
      (`CharacterSelectView::Animate`, `AnimateOthers`, `ClassRandomAnimation`), so the picks' swings
      are heard from the camera. Checked with `scene_preview --char ... --idle MS --sound`.
    - **Not checked:** explore mode's animations, footsteps and door, and the creation close-up, on
      Windows.
    - **Not checked:** the room's fidgets and swing sounds out
      of explore mode and the others' in it, live or on Windows.
    - **Not checked:** the face picker in the zone (/facepick, `FrontEnd::ActivateFacePick`,
      `frontend/face_pick.*`, which character creation shares): not checked live (`OP_FaceChange`).
24. **[UNCHECKED]** **Auto attack and melee** (`frontend/combat.*`, `FrontEnd::ToggleAutoAttack`).
    - **Done:** auto attack (`__Attack`) goes on and off by the Autoattack key, the Actions window's
      Attack button (CombatPageWndNotification) and /attack (ExecuteCmd 8's checks and eqstr
      12368..12371), off sitting or otherwise not standing (DoPassageOfTime), opening a bank or
      asking a merchant (1466), entering a zone, our target dying or going and our death; on with
      AttackOnAssist; DoPassageOfTime sends OP_AutoAttack2 and OP_AutoAttack as it changes. The
      combat music follows it (/combatmusic, `CombatMusic`); the player window's red lasso blinks
      (UpdatePlayerWindowState, by the clock: README's Custom changes); a trade asked meanwhile is busy (msg_req_trade). The zone's swings
      of ours play on our model with their sound. OP_Damage that isn't a spell's:
      ReportSuccessfulHit's hits, misses and defences, the skill's or race's verb, the environment's
      damage, their colors, the victim's D02 (or the environment's animation) and get-hit, flesh-hit
      and block sounds, the attacker becoming our target, a hit on us closing the book, standing us
      up and taking its HP at once. OP_Death: ReportDeath's killing blow and death lines, closing a
      dead partner's trade, merchant or bank. Checked live against a sewer rat in South Qeynos
      (`eqclient --attack`) and through its replay.
    - **Left out:** a swing of ours that comes while we kneel, which eqgame plays standing up
      (README's Left out).
    - **Done:** skills (`frontend/abilities.*`, `frontend/skills.*`): InitializeSkillData's table
      (taken from the exe by running its decompile), HasSkill, the Actions window's ability and
      combat skill buttons ([Abilities], [CombatSkills]) and SkillsSelectWindow to pick them,
      /doability, the ability timers and the combat timer (hastened), UseSkill's combat skills
      through DoAttack 100 and CanIHitTarget to OP_CombatAbility (checked live: a kick), and forage,
      sense heading, mend, taunt, intimidation, disarm, disarm traps and sense traps. /filter and
      /serverfilter (`frontend/filters.*`, [Filters]) sent to the zone as OP_SetServerFilter.
    - **Done:** a melee hit on us takes off our invisibility and pushes us (IWasHit); our death
      (`frontend/death.cpp`: CEverQuest_ReportDeath_ClearOutRentables, ClearOutRentables, IDied)
      takes our temporary items (NoRent 0, a temporary bag with its contents), closes the loot
      window (DoorLoading_), puts the camera in the overhead view (1) and lays us down (D05) to the
      death music, and nothing moves us; 2 s on, "Returning to home point, please wait..." (eqstr
      539), PrepareLocalPCForRepop (in a group our invitation dropped, the raid's reset, a corpse's
      looting ended), OP_ZoneChange to the bind zone with reason 10 and
      CDisplay_SwitchToDefaultCameraMode (RealRender_World's DeathTimer, MoveToZone); the zone
      refusing that, MoveToZone_2's "Your Home Zone is unavailable, going back to Character
      Selection Screen!" and OP_Logout at once. While the DeathTimer runs a merchant, banker, our
      guildmaster and /consider don't answer the right button (EQ_3DView_MouseUp). DoPassageOfTime's
      KnockedOut at 0 HP or under (lying down, StunnedState 3, the overhead view, eqstr 12877) and
      GetConscious over 0 (12876, the default view, up as from kneeling); OP_GMKill naming us
      ("struck down by the gods", 1391: wave 0x8f, HP -10000, the DeathTimer back to 0). Our own
      death (SendDeathMessage, `ZoneSession::SendDeath`): under -10 HP with no DeathTimer
      (DoPassageOfTime: skill 0x17, no killer), or a fall that takes us there (ApplyDamage: skill
      0xfc, in place of OP_Damage), OP_Death to the zone and ReportDeath here. A spawn becomes its
      corpse (Type 2, `ZoneSession::BecomeCorpse`) after its death is told, as IDied does; our death
      lets go of the group's spawns until they come in again, the group changes or the next zone
      (`Group::ReleaseSpawns`). Checked live (an NPC's Cazic Touch) and through its replay
      (`frontend_preview ... death`).
    - **Done:** our own swings (`frontend/melee_attack.cpp`): ProcessControls swings each hand while
      auto attack's on and we have control, on `__RangeAttackReady` and DAT_007cd845
      (DoPassageOfTime readies the secondary by its weapon, hand to hand empty, else the primary's
      delay), through DoAttack 13 and 14: its hastened delay (a monk's and beastlord's fists by
      level), the stance messages, CanIHitTarget's ("too far away", "cannot see"), and the fatigue a
      swing or shot costs by the weapon's weight; any attack ends invisibility and hiding
      (eqstr 12682) and puts the weapons back in hand after shooting. Haste is TotalSpellAffects'
      SPA 11 branch (`Buffs::AttackSpeed`): the worst slow, else the best spell and worn haste (110
      under level 26) less the doubled 100, overhaste, bard haste, capped by level. UseSkill's sneak
      (OP_Sneak, the zone's SpawnAppearance 15, InitSneakMod's speed), hide (OP_Hide,
      VisibilityState through UpdateMyVisibleStatus, ended by moving, attacking or using it again),
      feign death (stance 115, OP_FeignDeath), bind wound (kneeling, OP_Bind_Wound and its answers
      1432..1436), begging and pick pockets (one timer, msg_beg and msg_steal's coins and stolen
      item), fishing (pole and bait checks, the cast's animation, DoFishingEvent's hook and splash
      sound, moving calls it off) and tracking's OP_Track (`frontend/abilities.*`). Sense heading
      and hide read `EQ_Character::Skill` (`GameValues::Skill`, see 37). Checked live: the swings'
      messages, sneak, hide (a step ends it, using it again stops it), feign death, pick pockets'
      answers (the zone's level range and empty pockets), fishing (the cast, a catch), and bind
      wound's, begging's and fishing's refusals (`frontend_preview ... verify`).
    - **Not checked:** a pick pocket that takes coins or an item (the NPCs in reach of the test
      rogue had none).
    - **[DONE]** **Range attacks** (`frontend/ranged_attack.cpp`).
      - **Done:** the Range button and a hot button holding it when `__RangeAttackReady`
        (DoPassageOfTime: the primary's delay, or the range item's after a shot, hastened, a bow's
        by a quiver too), DoAttack 11's checks (standing, too close 12698, too far above or below
        12699, CanIHitTarget with the bow's and arrow's reach), HandleAmmo (12875; a stack of
        throwing weapons split to the ammo slot), DoMissileHit's turn to face them and
        OP_CombatAbility {target, 11, skill}, the ammo used (OP_DeleteCharge, the last of a stack
        taken from the general slots or bags) or the weapon thrown (OP_MoveItem to -1), and the bow
        held while shooting. `EQPlayer::AimAtTarget` (`FrontEnd::AimAtTarget`): turned and pitched
        at them only when both the bearing and the pitch are within 64 of ours. Our arrow is the
        zone's OP_Projectile back to us, as eqgame's (DoAttack makes its own EQMissile only with no
        target). Checked live with a Short Bow and arrows: too close (12698), out of sight, a shot
        (OP_CombatAbility, OP_DeleteCharge of the ammo, the zone's OP_Projectile and miss) and the
        bow in hand.
    - **[DONE]** **DoAttack's other refusals** (`FrontEnd::AttackRefused`, `AttackHeld`).
      - **Done:** stunned (1) says 125; frozen (2), knocked out (3), dead (4) and the profile's
        +0xd00 (`ZoneProfile::attack_block`, int 3332) refuse silently, for swings, shots and
        combat skills.
      - **Done:** DAT_007985f0, set and cleared by MSG_HARMLESS_SET and MSG_HARMLESS_CLEAR (0x4078,
        0x40c9, naming us: `ZoneSession::Harmless`). Checked on replay (`frontend_preview ... slash`):
        EQMacEmu doesn't send them.
      - **Notes:** StunnedState 7 refuses too, but nothing in eqgame sets it. DAT_00798560 (CanIHit
        always passing, no missiles sent) is set by nothing online.
    - **[DONE]** **The tracking window** (`frontend/tracking.*`, `CTrackingWnd`).
      - **Done:** /trackplayers, /tracksort, /trackfilter, DoPassageOfTime's direction lines.
        Checked live: a ranger's Track opens it with the zone's list.
      - **Notes:** a selection isn't kept across a refresh (UpdateTrackingList's callers all pass 0,
        so neither is eqgame's).
    - **[DONE]** **The AA and innate abilities' leftovers.**
      - **Done:** Lay on Hands and Harm Touch (CastSpell gem 9 of 87 and 88, the AA's recast cut),
        their names (`CEverQuest_GetInnateDesc`'s 6605, 6606, as `SkillName`). Slam (111,
        `Abilities::Slam`): InitInnates' +0xc86 by our spawn's race (2, 9, 10, 90, 92, 93; an
        illusion's too), listed first in the skill picker, its button down with the combat timer,
        and UseSkill's 'o' as DoAttack(100, Bash) without the shield check (checked live: the
        zone's bash). UseSkill's horse check: ActorInfo's Mount or a buff of SPA 113 (12393).
        Fishing's pole in its hand as the cast starts (`UpdateItemSlot` of GetTextureSlot's 7 or 8,
        `FrontEnd::m_held_slot`, over a bow shooting left there) and the hook's splash
        (`DoParticleEffect(2, spells.eff record 61, us, the surface, 0, 500)`: DAT_00667810,
        `ZoneView::FishingSplash`), checked live. Another player's: `CEverQuest_StartCasting` of
        spell 0xffff (`ZoneView::OthersFishingSplash`), which `../my-eqmac-server`'s `TryFishing`
        sends (upstream EQMacEmu's doesn't), checked live with Claudebot watching.
      - **Notes:** someone picking our pockets (msg_steal 0xff: 12897 and the answer) never comes:
        EQMacEmu's `Handle_OP_PickPocket` turns a player victim down (STEAL_PLAYERS) and tells only
        the thief.
    - **[UNCHECKED]** **PvP** (`frontend/pvp_rules.*`, `FrontEnd::AllowedToAttack`,
      `SpellAllowedToAttack`).
      - **Done:** AllowedToAttack whole, for swings and for spells landing on us, by the server's
        ruleset (DAT_006ec740: PvP flags, the race teams 2, the deity teams 4), duels, groups and
        arenas (`MovePlayer`'s SwimmingUnknown2 for us and every spawn, 12009 on entering); HitBySpell's
        checks before it and after (group only spells, Alter Plane's level, our invisibility gone to a
        detrimental spell, Screech's immunity 12448); CastSpell's (210), bandaging's (145) and
        stealing's (12412, 12413) deity rules; TotalSpellAffects' half as much again on resist debuffs;
        the Book of Discord's question (0x41cf).
      - **Not checked:** live against another player, on a server with a ruleset, or in an arena:
        checked by `parser_tests` and on replay (`frontend_preview ... pvp`).
      - **Notes:** two guilded players' swings are let through to the zone, as in eqgame. EQMacEmu
        never sends 0x41cf, and Viscid Roots in HitBySpell does nothing (GameLogic.md).
    - **[DONE]** **/filter's client side**.
      - **Done:** the bad word filter (`Babel::Speak`'s `BadWord`, `bad_word_class` @005054e4's
        list) on channel text (msg_new_text) and emotes (3).
      - **Notes:** the chat channels' filters are the chat windows' Chat Channel menu (3). The old
        UI's hit windows are 46's; /hitsmode and /clearhits are done as the new UI has them.
    - **[DONE]** **Fatigue's own changes** (`FrontEnd::ProcessFatigue`, `EQ_PC::ProcessFatigue`
      @004d0424, from DoPassageOfTime's 6 s tick).
      - **Done:** up 1 out of food or drink, running and moving, or swimming (5..10); down 10 when
        it hasn't changed since the last tick and we're fed and watered. Checked live against the
        zone's OP_Stamina, which runs the same rules (`Client::DoStaminaUpdate`).
      - **Notes:** a swing's fatigue (DoAttack's roll by the weapon's weight) is rolled by the zone
        too, apart from ours, so the two differ by a point until its next OP_Stamina, as in
        eqgame.
    - **[DONE]** **Berserking.**
      - **Done:** OP_BerserkStart and OP_BerserkEnd (0x41a9, 0x41aa; ActorInfo+0x42c) set
        `ZoneSession::Berserk`, which STR (`EQ_Character::Str`: level / 10 + 9 under 56 drunk) and
        ATK (`compute_tohit`: level * 2 / 5 while Drunkness / 2 is 20 or under) count. Past that
        the `__ftol` the decompile loses is the to-hit times (110 - Drunkness / 2) hundredths, 1 at
        most (from the disassembly, 0x4b9c04..0x4b9c3d), with no berserk part:
        `GameValues::DrunkFactor`.
    - **[DONE]** **The blood** of our crushing, slashing, piercing, backstab and bash hits
      (`SpellEffects::SpurtBlood`, `CDisplay::SpurtBloodOnDag`).
      - **Done:** BSPURT_PCD bound to the victim's `<tag>_BLD_DAG` (`Combat::Report::blood`); a
        mesh-less model (IVM, race 127) gets its actor, its bones there to bind to. Checked live:
        a sword's hits on a gnoll and a klicnik make none (no bone), as in eqgame.
      - **Notes:** only chequip's and potorment_chr's IVM have the bone; global_chr's, the one kept
        (the globals searched first, 21), hasn't, so nothing bleeds, as in eqgame.
    - **[DONE]** **DoPassageOfTime's HP tick** (`FrontEnd::HitPointsTick`).
      - **Done:** a mez broken by a DoT runs `SetGenericEnvironment_StunRelated` (@004c0102, on the
        character: the listener's room, StunnedState 0 and the stun timer, 12480) through
        RemovePCAffectex and again after, as ApplyDamage does (`FrontEnd::StunRelated`); a mez
        fading or clicked off runs it once. A dead group member's gauge checked live (their corpse
        at -11, the gauge empty under their name).
      - **Left out:** the locale's (DAT_00799770 1) regen of 6, 10 sitting, under level 21 is left
        out (English is 0).
      - **Notes:** a monk's 2 past level 50 reads ActorInfo+0x18e, which every write in eqgame sets
        to 0 (MakeMeVisible, DoPassageOfTime, HitBySpell, IWasHit, ChangeStance, EQPMInfo's
        constructor): it never applies, nor in ours.
    - **[DONE]** **MoveToZone_2's refusals** (`FrontEnd::MoveToZone`, `ZoneRefused`).
      - **Done:** stance 102 asks nothing; Paineel without its file (12384); deity 20000 always
        refused; dead or a name with an apostrophe (@00546057, mislabeled `strlen`) logs out; the
        answer's message in color 13, or 12385 under the current zone's `GetMinLevel`
        (`ZoneMinLevel`) or 12386 for a zone the table doesn't know; off the boat, to the safe
        point, SavePC(0x20). Checked live: a zone with no zone point near (the zone's ZoneDown, 0)
        says nothing and puts us at the safe point.
    - **[DONE]** **Being hit on a mount** (`FrontEnd::ApplyCombat`): ReportSuccessfulHit's
      ChangeStance(100) on a horse, after the book's closed and sitting or kneeling stood up.
      Checked live riding (the Luclin models): no sitting on the horse, so standing it changes
      nothing, as in eqgame.
    - **[DONE]** **Disarm's answer** (`msg_disarm` @004dfc2a, `Abilities::ZoneEvent`'s
      `DisarmAnswered`).
      - **Done:** says 12890 and 12891.
      - **Notes:** its `EQ_PC_CheckSkillImprove` 16 on a success isn't ours (the zone's
        `OP_SkillUpdate` is). Its status 0xff, us being disarmed, is never sent (37).
    - **[OUT]** **`EQ_Character::GetSkillBaseDamage`** (@004bdc9c, with `CheckRaceFactionBonus` and
      `ElementResistDmg`).
      - **Notes:** DoAttack writes it to the fist item's damage (+0xfa of DAT_0079129c) for a
        bare-handed swing or a combat skill; the only readers are DoMissileHit (which sends nothing
        for 13 and 14, and for 100 only {target, 100, skill}) and EQMissile's constructor (a shot
        with no target, which CanIHit turns down online). DoPassageOfTime reads only the fist's type
        and skill. Nothing a player sees depends on it; the damage is the zone's.
    - **[DONE]** **TotalSpellAffects** (`Buffs::Total(spa, worn)`).
      - **Done:** the worn items' effects with eqgame's flag at every caller, SPA 3's, 11's and
        120's own sums; DoMeditation's SPA 15 is the worn items' alone
        (`CalculateSpellEffectModifier`).

25. **[UNCHECKED]** **What eqgame tells the zone that we don't** (`ZoneSession::SetRunMode`, `SavePC`,
    `CurrentProfile`, `ReportEnvDamage`, `ReportDamage`, `SafeFallSuccess`, `TargetGroupBuff`;
    `FrontEnd::SavePC`, `TakeFallDamage`, `ApplyDamage`, `ProcessEnvironment`).
    - **Done:** OP_SetRunMode as we walk or run (`DoPassageOfTime`'s `__RunWalkState`). OP_Save as
      `CEverQuest::SavePC` (@00535eca) builds it: `crc32mem` of the profile as eqgame has it then
      (`CurrentProfile`: the level, highest level, experience, practices, HP, mana, ZoneEnter from
      where we are, coins, skills, book, gems, the buffs as they are, zone, bind, guild, hunger,
      thirst, drunkenness, air, fatigue, AA points, anonymous, GM, boat, the armor's materials and
      tints, the primary's and secondary's IT numbers, +0xd24, and every item number and common
      item's properties written again from the inventory) and each caller's why byte; its callers
      (every 181 six-second ticks with "%1 saved." (12322) after it, the bank, merchant and loot
      windows closing, a finished trade, /anonymous, /roleplay, the options' Anonymous and
      Roleplaying, a bind, `msg_stat_change`'s GM flag and anonymous state on us, a zone refused
      from the safe point; not while the zone's answer to something is waited on), and
      `OP_ClientError` (0x4148) from its check of the item numbers. `SavePCForce` (@0052b089)'s
      `OP_SaveOnZoneReq` (0x4155) before `OP_DeleteSpawn`, as a zone change is approved (not going
      home dead) and after a camp's `OP_Logout`. `ApplyDamage` (@004c0150) as its callers have it:
      races 141, 72, 73, 114, dead, frozen and linkdead spared, divine aura, `OP_EnvDamage` for
      0xf4, 0xf6 and 0xfa..0xfd only, "You were hit by non-melee for %1 damage." (12481), a mez
      broken and a spin by chance (12480), a rune's share, then `OP_Damage` or our death. A fall's
      `OP_SafeFallSuccess`, `ProcessEnvironment` (@004c0e32: lava, `VW` water, Lxanvom's rot) each
      second, drowning (`ProcessAirSupply`, 34), /targetgroupbuff and DoMainLoop's OP_TGB.
      `CheckForUnderFloor`'s `OP_SafePoint` (22).
    - **Not checked:** live or on a replay (no server was running and no recording was at hand):
      OP_Save's and OP_SaveOnZoneReq's bodies, the lava, cold and rot damage, a rune taking
      environmental damage, a mez broken by it.
    - **Left out:** `SavePC`'s `vehicle_premove` frame for ZoneEnter on a boat (ours is the world's
      place) and an item's property bytes other than its charges as they've changed since the item
      came (ours are the item packet's).
    - **Notes:** `OP_ClientError` never goes in practice: `SavePC` writes only item numbers over 999
      before it looks for any from 0 to 999. `CConfirmationDialog::ProcessConfirmation`'s city bind
      (type 4, 0x18) is the old UI's and nothing opens a type 4 confirmation. `CEverQuest::Camp`'s
      `DAT_0079875c` (our HP) and `DAT_00798744` are written and never read. EQMacEmu reads none of
      OP_Save's or OP_SaveOnZoneReq's body.
    - **[BLOCKED]** **The checksums** `ProcessGameLoop` sends the world as the game starts (and
      `CEverQuest_HandleWorldMessage_do_quit` again): `SendSpellChecksum` (@004f2cf6, 0x4135, a CRC
      over `spells_us.txt`) and `SendExeChecksum` (@004f2ed0, 0x4139, over eqgame.exe's own file).
      - **Notes:** EQMacEmu's world checks one only when it comes (`Client::HandleChecksumPacket`:
        three known values, else the connection closed), so ours sends neither. The exe's can't be
        worked out here (we never read eqgame.exe): ask before sending a constant.
26. **[UNCHECKED]** **Guilds** (`frontend/guild.*`, `ZoneSession`'s guild packets).
    - **Done:** ours (EQ_Character's GuildId and GuildStatus, the profile's @4946 and @4967) and
      each spawn's guild and rank; /guildinvite, /guildremove, /guilddelete (the confirmation
      dialog, 0x17), /guildstatus, /guildleader, /guildwar, /guildpeace and /guildmotd as eqgame
      checks and says them; an invite or promotion asked (msg_invite_guild, category 0, Receive
      Guild Invites, the 3/4/5 and rank + 10 answers), war and peace asked of our leader
      (msg_guild_war, msg_guild_peace, 8 and 9) and refused (handleRequestDenial), a member's rank
      (msg_guild_list), our guild disbanded, a guild added (save_guilds2), the MOTD (asked for on
      entering the game, printed), the players' unknown guilds asked for (OP_GetGuildsList), and
      SpawnAppearance 22 and 23's messages. Checked live: the commands, the MOTD and /guilddelete.
    - **Not checked:** live: an invite from another player (needs a second character in the guild),
      war and peace (EQMacEmu ignores OP_GuildWar and OP_GuildPeace), 0x411e and 0x4127 (it never
      sends them).
    - **Notes:** the guilds file eqgame keeps (`guilds2.dat`: `load_guilds`, `save_guilds`,
      `GuildFileChecksum`, the CRC sent with OP_GuildsList). EQMacEmu's world sends the list
      whatever the checksum, so ours sends 0 and keeps none.
27. **[UNCHECKED]** **Raids** (`frontend/raid.*`, `frontend/raid_window.*`,
    `ZoneSession::RaidCommand` and the zone's `OP_RaidInvite` and `OP_RaidUpdate`).
    - **Done:** `CRaid`'s state (@0049cf43), `HandleC2SRaidMessage` and `HandleS2CRaidMessage` with
      their messages, the raid commands as eqgame checks them (Planes of Power or a test server),
      the raid window (`CRaidWnd`: the grouped and ungrouped lists, ranks, class colors, the
      selection and its highlight, the buttons, /raidwindow and Toggle Raid Window) and the raid
      options window (`CRaidOptionsWnd`: the loot type combo, the looter list, the class color
      buttons through the color picker). Checked live with a second player (`eqclient
      --raid-invite`, `--raid-accept`; `frontend_preview ... raid`), the chat window's raid default
      channel (/channel rsay), and leaving the raid as a camp ends.
    - **Not checked:** live: renames (2), group moves (3), 7, 12, 13 and the separator rows' look
      (the window shows six rows; EQMacEmu puts each member in their own group).
28. **[UNCHECKED]** **Alternate advancement** (`core/alt_adv.*`, `frontend/aa_window.*`).
    - **Done:** the table and `AltAdvManager`'s rules (`AltAdvEntry_initializeAltAdvancement`,
      `Add_MGB_for_Beastlords_fix`, `CalculateAbilityPointCost`, `TotalPointsInSkill`,
      `GetAbilityRequiredLevel`, `CheckAbilityRequirements`, `CanTrainAbility`,
      `GetCalculatedTimer`, `IsAbilityReady`, `GetAbilityReqs`, `GetAbilityTitle` for our own
      title), the ranks from the profile and `OP_RespondAA`, the timers from the zone's
      `OP_AAAction`, the AA window (`CAAWnd`: `Init`, `Update`, `UpdateSelected`, `UpdateTimer`,
      `OnProcessFrame`, `WndNotification`'s "-", "+", Train, Done, rows and tabs), /alternateadv,
      Toggle Alt. Adv. window and the inventory's Alt. Adv. button; the window's Hotkey and AA hot
      buttons (`CCursorAttachment::Activate` type 4, 0x78 + id; `CHotButtonWnd::OnProcessFrame`'s
      words and checked state; `DoHotButton` and `DoPassageOfTime`'s "/alt activate";
      `DoHotButtonRightClick`'s `CAAWnd::Activate` and `ShowAbility`).
    - **Done:** the passive abilities where the system is ours: the stats and resists and their caps
      (`CalculateMaxStatAA2`, `CalculateMaxStatAA`), max mana by them, max HP (`CalculateMaxHPAA`),
      the run speed (Innate Run Speed, Fleet of Foot), Innate Metabolism, the trap, feign and hide
      timers, Nimble Evasion, 2 Hand Bash, New Tanaan Crafting Mastery, Acrobatics, Endless Quiver,
      the spell display's `GetAACastingTimeModifier` and Permanent Illusion's duration,
      `DoMeditation`'s 0x77 and 0xe0, and Jam Fest (0x5e: a bard's own songs count 1, 3 or 5 levels
      more in `CalcAffectChange`, `Buffs::OurValue`) and Permanent Illusion in a decaying illusion's
      value (its 10000 ticks, only a beneficial SPA 0x3a spell's).
    - **Done:** the book's 0x7b (`frontend/spell_book.*`), the pet window's Animation Empathy
      (`CPetInfoWnd::Update`) and Lay on Hands' and Harm Touch's recast
      (`AdjustSpellRecastTimeByClassAbility`, `frontend/spell_cast.*`).
    - **Not checked:** Jam Fest not checked live (no bard test character).
    - **Not checked:** live: the PoP pages trainable (61 and up with the Planes of Power), a GM's
      "(ID#n)".
    - **Notes:** nothing to do on the client: the "archery and throwing rolls"
      (`CheckArcherySuccess` 0xba..0xbd, `CheckThrowingSkill` 0x51) are DoAttack 13 and 14's double
      attack and dual wield rolls, which send nothing; a bard's instrument and singing mastery
      (`CalculateBardSongMod`) is `CastingRequirementsMet`'s, offline only (the zone sends the
      song's modifier in `OP_Action`); Viscid Roots (0xbe) in `HitBySpell` only goes to
      `EQ_Character_SetLocalVar`, an empty stub; Stalwart Endurance (0xde) is only `ApplyDamage`'s
      stun, which needs an attacker's bash or kick, and the client's callers (falls, drowning, the
      environment) have none.
29. **[UNCHECKED]** **Friends, ignore, inspect and notes** (`frontend/friends.*`,
    `frontend/inspect_window.*`, `frontend/player_notes.*`).
    - **Done:** `CFriendsWnd`, /friends, /ignore, /who all friend (OP_FriendsWho), `[Friends]` and
      `[Ignored]` in the character's ini, `CEverQuest_BeingIgnored`; /inspect,
      `CEverQuest_doInspect` from `RightClickedOnPlayer`, `msg_req_inspect`'s answer, the inspect
      window (`msg_inspect`: their worn items and their inspect text, read only; ours editable when
      we inspect ourselves, `AcceptInspectText` keeping it as `[InspectText] Text`;
      `CheckInspectionDistance`, `PlayerBeingDeleted`) and `[Defaults] ShowInspectMessage`;
      `CPlayerNotesWnd` and /note with `notes.txt`. `RightClickedOnPlayer`'s TargetType returns
      (0xb, 0x41, 0x43, 0x3c, races under 0x8cd) before /consider and the inspect.
    - **Notes:** the inspect's `CursorItemSet` is only ever set for an item on the cursor (coins are
      `CursorMoneyType`, a hot button sets neither), which is what ours checks.
    - **Not checked:** inspecting live against two clients: only checked with injected packets in
      the preview.
    - **Notes:** 0x4243's ignore check (EQMacEmu never sends it).
30. **[UNCHECKED]** **Pets** (`frontend/pet_window.*`, `ZoneSession::PetCommand`, `MyPetId`).
    - **Done:** the owner's ActorInfo `PetID` (`EQPlayer::EQPlayer`, `~EQPlayer`, `OP_Charm`'s
      `updatePetTargetInfo`), SpawnAppearance 25 and 27, the pet window (`CPetInfoWnd`: `Update`,
      `WndNotification`, `GetButton`; Animation Empathy's buttons, Sit/Stand), /pet (@004f8754,
      `IssuePetCommand`, `findEntityByPartialName`, `OP_PetCommands`), a pet button held onto a hot
      button and pressed there, labels 68 and 69. Checked live (`eqclient --pet`) and on replay
      (`frontend_preview ... pet`).
    - **Done:** `IssuePetCommand` 15 (/pet target) and `findEntityByPartialName` walk
      pinstSpawnList's order, newest spawn first and ours last (`PetWindow::SpawnList`,
      `ZoneSpawn::created`), so a tie goes to the newest. The player window's Pet Display toggle
      (`FrontEnd::BuildPetMenus`, `PetMenuPick`: `CPlayerWnd::WndNotification`'s +0x144).
      `parser_tests`' `PetCommandsTakeTheSpawnListsFirst`.
    - **Not checked:** /pet target and a tied /pet attack live with two pets or two as near.
    - **Left out:** 15's write of 1 to `DAT_007f9574`+0xe64: `EQ_Main`'s, the old UI's redraw
      flag (46).
31. **[UNCHECKED]** **Death's dialogs and corpses** (`frontend/death.cpp`).
    - **Done:** `msg_resurrect` (@004e1f5f, `OP_RezzRequest` to us, eqstr 10001 or 10000; unanswered
      with the dialog up) answered by `OP_RezzAnswer`, `msg_resurrect_complete` (@004e212b: buffs
      cleared, under 100% no mana, a third of our HP and Resurrection Effects (756, 757) in slot 0,
      then to the corpse or MoveToZone reason 9); `msg_sacrifice` and `msg_translocate` (@004e1afe,
      @004e1c3e: the questions, No at once with the dialog up, `OP_Sacrifice` and `OP_Translocate`
      from ProcessYes and ProcessNo, and a translocation's move, to the bind point for 1334, 1422
      and 3243); /consent; /corpse (@004f5eeb, `OP_GMSummon`) and /hidecorpses (@004fb5eb). Checked
      live against EQMacEmu and through the replay (`frontend_preview ... rez`).
    - **Done:** the corpse's name as `EQPlayer::IDied` (@0050b637) makes it (`CorpseName`,
      `ZoneSession::BecomeCorpse` with the `OP_Death`'s corpseid, +4): a player (Type 0, deity not
      20000) `"%s's corpse%u"`, anyone else `MakeNPCCorpseName` (@004ef4be: cut to fit 64 with
      `"'s_corpse%u"`, each of the last three characters ending it there if a digit); ours renamed
      too, until the next zone. `parser_tests`' `CorpseNamesAsIDiedMakesThem`.
    - **Not checked:** the corpse names live (an NPC's and ours, against the names
      `Corpse::CalcCorpseName` gives the spawns EQMacEmu sends later).
    - **Notes:** corpse notes need nothing: TAKP's eqgame.dll hands every `OP_LootItemPacket` item
      to `msg_send_corpse_eq_equip`. `OP_CorpseDrag` from the zone (0x4114: "%1 has permission to
      drag corpse %2.", eqstr 1405); EQMacEmu never sends it.
32. **[DONE]** **Duels** (`frontend/duel.*`).
    - **Done:** /duel (@004fca55, `OP_RequestDuel`, `OP_DuelAccept`), /decline (@004fc966),
      `msg_duel` (@004e31b7, `OP_DuelResponse`, the ignore check), HandleWorldMessage's 0x40d0 and
      0x4029 branches, ReportDeath's (12100, 12101, 0x415e) and AllowedToAttack's duel branches (24).
      Checked live with Claudebot (`frontend_preview ... duel`).
33. **[UNCHECKED]** **The Bazaar** (`frontend/bazaar_window.*`, `frontend/bazaar_search.*`).
    - **Done:** the bazaar window (eqgame's CBazaarWnd: /trader, the satchels' items, prices in
      `BZR_<name>_<server>.ini`, Set Price, Clear, Add, Remove, Start under the stalls
      (`IsSpecialBazaarSpot`), End, List, `OP_Trader`'s answers and `bzrlog_*.txt`), the search
      window (CBazaarSearchWnd: /bazaar, the combos, Find, the results, sorting by a heading,
      Request Item and the right button on a result, Welcome), a trader's shop in the merchant
      window (`OP_TraderShop`, `OP_TraderBuy`, `OP_Trader` 4), `OP_BecomeTrader` and SpawnAppearance
      31 (`ZoneSpawn::trader`), the trader tag and color on names, /who's traders, the Bazaar's
      welcome on entering, the toggle keys and Escape. Checked live with Claudebot
      (`frontend_preview ... bazaar`).
    - **Done:** the search list's columns sizable (the constructor's ItemList+0x13c) and their
      widths kept in the UI ini's `[BazaarSearchWnd] ItemList_ColWidth_<n>` (`LoadIniListWnd` as
      it's activated, `StoreIniListWnd` as it goes; not while `ReloadUI` runs without the ini,
      `DAT_0062a78c`); its price boxes digits only (`AlphaNumericOnly` 3).
    - **Done:** every InvSlot's picture tinted 0xc0c0c0, white under the mouse
      (`InitializeInventorySlotWindow`'s 0x128 and 0x124), the bazaar window's set over them.
    - **Not checked:** the column widths kept, live.
    - **Done:** `CEverQuest_IsOkToTransact` whole: our DeathTimer, deity 20000, and on a boat only
      that it's a rowboat (race 141), whatever else is up (there's no mount check); every wait on
      the zone counts, a spell's too (`SpellCast::AnyWait`). Checked on a replay of a ship
      (`frontend_preview ... boats`).
    - **Notes:** `msg_snd_trader_eq`, 0x4217, is the old UI's: 46.
    - **Not checked:** Request Item and the right button on a result live.
    - **Notes:** a trader's stack shows 1 in the merchant window's slot, which is what the zone
      sends: EQMacEmu's `Client::BulkSendTraderInventory` takes the trader's count only for an item
      with charges (`ItemQuantityType` Quantity_Charges), leaves a stacking one's Charges at 1, and
      the Mac serializer (`common/patches/mac.cpp`) never sends `MerchantCount`. Buying is
      unaffected (the quantity window offers up to `MaxBuy`; the zone checks the trader's stack).
    - **Notes:** EQMacEmu builds `OP_MoneyUpdate` for a sale but never sends it: the trader's coins
      come as `OP_TradeMoneyUpdate`. RightClickedOnPlayer's "with a customer" (1468) reads an
      ActorInfo field nothing in eqgame sets; we always ask.
34. **[UNCHECKED]** **The smaller windows**, each opened by its command or key:
    - **[UNCHECKED]** **Breath** (`FrontEnd::BreathPassageOfTime`, `CBreathWnd`).
      - **Done:** `CanIBreathe`, `MaxAirSupply`, `ProcessAirSupply` and drowning's `ApplyDamage`;
        `AirSupply` from each profile.
      - **Not checked:** checking it in water live.
    - **[DONE]** **Alarm** (`frontend/alarm_window.*`).
      - **Done:** `CAlarmWnd`'s Activate, WndNotification, SaveAlarmWindowVisibilitySetting and
        ProcessAlarmTrigger; /played's 6684. The time left window (`frontend/time_left.*`,
        `CTimeLeftWnd` @00437c5b), made for a session length above 0, which neither TAKP's
        eqmain.dll nor EQMacEmu's login ever gives (`FrontEndConfig::session_seconds`, 0).
      - **Done:** `TellInGame` takes the in-game confirmation dialog over from any question up
        (`AskInGame`'s, Destroy's, the spellbook's, the loot window's NO DROP one and dropping's:
        `LootWindow::CancelConfirmation`, `GroundItems::CancelConfirmation`), as
        `CConfirmationDialog::Activate` answers the old one No.
    - **[DONE]** **Help** (`frontend/help_window.*`).
      - **Done:** /help; the help window, `CHelpWnd_SetFile`, `CStmlWnd_LoadPage`, the box's
        history, Back and Contents, links, and its page keys: `GameInstance_handleKeyboardInput`
        @0041f731, Shift with Page Up or Page Down scrolling `Display` 98 pixels while the window
        itself has the keys, `ScrollPageKey`.
    - **[OUT]** **Music player** (`MusicPlayerWnd` @004285e3, its play-list at `EqSoundManager`+0,
      `CFileSelectionWnd` @0041af9a, /mp3 @004fa1cc, Toggle Music Player Window 110).
      - **Left out:** a media player of the player's own files, nothing of the game's (README's
        Custom changes, Left out). The key does nothing, /mp3 isn't supported, and labels 75..79 and
        gauge 22 show an empty play-list's. /music (`[Defaults] PlayMusic`, which nothing reads) is
        kept.
    - **[DONE]** **Load UI skin** (`frontend/loadskin_window.*`).
      - **Done:** `CLoadskinWnd`'s constructor, Activate, `UpdateSkinList` and
        `HandleWindowNotification`, from the options' button; /loadskin @004f8655,
        `FrontEnd::LoadSkin`; the reload is 1's.
    - **[DONE]** **Video modes** (`frontend/video_modes_window.*`).
      - **Done:** `CVideoModesWnd`'s constructor, `Init`, `AddVideoModeToAvailableResolutions`,
        `UpdateSelection` and `WndNotification`'s Accept, `FrontEnd::ChangeVideoMode` and
        `VideoModeChanged` with eqstr 6682's 15 s and `RestoreOldMode`; from the options' button and
        Toggle video mode window, 106; `frontend_preview ... videomodes`. Kept as Gnomebrew.ini's
        `[Display]` Width and Height.
      - **Left out:** `[VideoMode]` BitsPerPixel and RefreshRate aren't kept (a window has the
        desktop's).
    - **[UNCHECKED]** **Bug report and feedback** (`frontend/bug_report.*`).
      - **Done:** `CBugReportWnd`'s `ResetPositionAndUIState` and `WndNotification`, `OP_Bug`;
        `CFeedbackWnd`, `OP_Feedback`; both checked live.
      - **Not checked:** the target box with a target checked live (only the no-target branch was).
    - **[DONE]** **/petition and /report**.
      - **Done:** `send_petition`, `UserPetitions`, `OP_Petition`; once a zone from
        `OP_SendExpZonein`, `collectUIElementsText`'s rows in view, `OP_Report`.
    - **[DONE]** **The text entry window** (`frontend/text_entry.*`, `CTextEntryWnd`).
      - **Notes:** the soulmark window's use of it waits on 36.
    - **[UNCHECKED]** **The gems game** (`frontend/gems_game.*`).
      - **Done:** `CGemsGameWnd` @0041cd06 to `UpdateGemsGameWindowUI` @0041e6f2, /gems @004fa556,
        `chs.dat`.
      - **Not checked:** not played on Windows.
      - **Notes:** a diagonal check off the field's start reads before it in eqgame (ours: no
        match).
35. **[UNCHECKED]** **The other slash commands** that still say they aren't supported, not under
    another item.
    - **Notes:** the table is at 0x609af8: 277 entries of {label eqstr, name, localized name, the
      handler, the GM level, the /help kind}. Ghidra missed the handlers only the table points at;
      they're read from the exe's disassembly.
    - **Notes:** the commands that still answer "<name> isn't supported yet." (`Command::None` in
      `frontend/chat_commands.cpp`) are all left out: /mixahead, /reversesound, /audiodebug,
      /mcicontrol, /webupdate, /voice, /microphone and /vrdelay (below), /edit, /wincolor,
      /invwinlabels and /newui (the old UI, 46), and /mp3 (the music player, 34).
    - **Done:** /split (`CEverQuest_DoSplit`; it doesn't close the windows DoSplit puts away,
      `DAT_007914a4` and `DAT_007952f4`), /yell with `msg_yell`'s directions, /loot, /charinfo
      (`FullZoneName` of the bind), /ttell (@004f839a: the target's name to its apostrophe, eqstr
      13090 for a name with '#' or '_' but an NPC corpse's; its `send_tell` also stops on
      `DAT_007985f1`, as the socials do, not known), /movelog (@004fba78: "yes" sends MSG_MOVELOG,
      0x41e4, which EQMacEmu ignores), /stopsong (@004f5c74: a bard's StopSpellCast2), /shield
      (@004fd688, `OP_Shielding`), /quit and /exit (@004fa8c5: the connection closed, the game
      ended), /log (@004fbad0, `eqlog`; [Defaults] Log), /keys (@004f8ec7, `OP_Key`), /dismount
      (@004ff5a6, `Mounts::DismountCommand`), and /adriver and /sdriver (@004f69f5: eqstr 12379
      only), /reverb, /resetwindows, /popmail and /alias (@0043777e, a bare `ret`: nothing said),
      /rtarget (@004ff62d: /target of the name typed or of the last teller, eqstr 13286 with no
      tells), /inspect (29) and /particledensity (@004ff0b3: `CDisplay::SetPCloudDensity` and the
      exe's two literal lines), /discipline (@004f4fb5, `frontend/disciplines.*`) and /surname
      (@004f3ddb, `CEverQuest_Surname`), /safelock (@004ff689; it leaves the window's close box
      alone, where `EverQuest_wndproc`'s WM_CLOSE is /quit, refused while locked or frozen) and
      /hotbutton (@004ff36a, `RegisterHotButton`), /mousespeed (@004f9e87; the cursor scaled by the
      host), /hitsmode (@00500373, `FrontEnd::HitsMode`) and /clearhits (@00500dba), /shownpcnames
      (@004ff9d9), /facepick (@004fffcb, 23), /dynamiclights (@004fda22), /showspelleffects
      (@004f9f4d), /viewport (@004ffb00) and /showgrass (@004faa05).
    - **Not checked:** /discipline checked on replay, `frontend_preview ... slash`, not live: the
      test characters are under 30; /surname the same. /mousespeed not checked on Windows.
      /viewport: the GPU renderer's not checked on Windows.
    - **[UNCHECKED]** **The chat channels** (EQMacEmu's UCS; `core/chat_session.*`,
      `frontend/chat_server.cpp`).
      - **Done:** the connection: `ChannelServerApi` (@0049c3cf) over SOE's UdpLibrary as eqgame
        sets it up (`ChatService`: session request and response, the keyed CRC, XOR, reliable
        channel 1 with fragments, acks and resends, combined packets, the 20 ms hold, keepalive,
        `GiveTime`'s 30 s silence), the login, `ChannelManager_ProcessChannelCommand` (@0049c6c7).
        `OP_SetChatServer` (`WorldSession`'s `ChatServer` event) to `ChatServerConnect` (@00524cae),
        `ChatServerGiveTime` (@00524885) each frame in the zone with `ChannelAutoJoin`,
        `CshOnMessage` (@00524b2c), `ChatServerNotificationAdd` and `Flush` (@0052498e,
        @00524a34), the connection dropped at character select (@00524e0e). /chat (@004f6439, and
        a line starting with `;`), /join (@00500106), /leave, /leaveall, /list, /announce, /1../10
        (`_SendToChannel` @00500266), /autojoin (@0050008a, `[Defaults] ChannelAutoJoin`),
        `ChatKeepAlive`, /reply to a name with a dot, /afk's line, /channel chat. GameLogic.md's Chat
        server.
      - **Not checked:** the front end on Windows. The connection was checked live with the console
        client (`eqclient --chat`): login, /join, a channel message and its echo, /list,
        /announce, /leave, a 900-byte message both ways in fragments. Someone else's join and
        leave lines (two characters on), and the `$` tells (EQMacEmu's UCS has no tell command),
        not seen.
      - **Left out:** opcode 6, a buddy's status: eqgame keeps a sorted list
        (`ChannelManager_UpdateChannelItem`) that nothing reads. Compressed packets (encoding 1):
        UCS uses none.
      - **Notes:** EQMacEmu's world names `[server] ucs`'s host from `eqemu_config.json` (default
        `eqchat.eqemulator.net`), and the server repo's world gives a local (LAN) client
        `[server.world] localaddress` instead, as for the zone address. UCS checks the mail key
        against the address world saw us at.
    - **[DONE]** **The client settings**, each a `[Defaults]` key in eqgame (ours go in
      Gnomebrew.ini):
      - **[OUT]** /mixahead, /reversesound and /audiodebug: left out (README's Custom changes, Left
        out: Miles' own, or read by nothing).
      - **[DONE]** /dopropertinting (@004fffdd).
        - **Done:** `Command::ProperTinting`: "on" or "off" written as `DoProperTinting` TRUE or
          FALSE with "Proper Tinting will be *ON*" or "*OFF*" "next time you zone.", nothing typed
          its two usage lines. Nothing in eqgame reads the key.
      - **[OUT]** /invwinlabels, /newui and /wincolor are the old UI's (46).
      - **[DONE]** /toggletell is a GM's (36).
    - **[OUT]** **Left out** (README's Custom changes, Left out): /mcicontrol, /webupdate, voice
      recognition (/voice, /microphone, /vrdelay) and the Miles commands (above). /edit is the old
      UI's (46).
36. **[UNCHECKED]** **GM tools**, for a GM account (`frontend/gm_commands.cpp`).
    - **Done:** /private, /broadcast, /emotezone, /find, /goto, /summon, /zone (`do_switchzone`'s
      question and answers), /kick, /kill (`CEverQuest_Kill`'s question), /delcorpse, /lastname,
      /hideme (and `_anonymous` of a target), /height, /becomenpc (its highest level in
      `pvp::AllowedToAttack`), /toggletell, /approval, /servers, /searchcorpse, /viewpetition and
      /deletepetition; from the zone `OP_GMFind`, `OP_GMKick`, `OP_GMZoneRequest`, 0x406e, 0x40c5,
      0x41a7, 0x4263, 0x40d2 (`LevelUpAffects`), 0x41bf (`msg_ability_change`) and `OP_GMBecomeNPC`
      on us. `InterpretCmd`'s GM gate stops at the first command a word starts. Checked live against
      EQMacEmu with Claudebot (`frontend_preview ... verify`), and on a replay what it never sends
      (`frontend_preview ... gm`).
    - **Not checked:** live: /delcorpse of a corpse (/kill's leaves none), and being kicked, summoned
      or gone to ourselves. EQMacEmu ignores /height, /approval, /viewpetition and /deletepetition,
      and never answers /searchcorpse (its query fails).
    - **Left out:** `LevelUpAffects`' `setSkillsByLevel` (the zone has the skills). /inquire, /praise
      and /warn do nothing, and the petition queue (`CPetitionQWnd` @0042d1ca, `msg_pq_update`
      @004dce71, `msg_pq_checkout` @004e42cf, ExecuteCmd 119) and soulmark windows (`CSoulmarkWnd`
      @00433258) aren't ours: InitGameUI only makes them for a GM with an `EQUI_GUIDE.xml`, which
      TAKP's UI files don't have.
    - **Notes:** EQMacEmu sends `PetitionUpdate_Struct` and `Petition_Struct` with a 64-bit
      `time_t`, so on a 64-bit server they don't match eqgame's 0xb8 and 0x8ac byte layouts.
37. **[UNCHECKED]** **What the zone sends.** Everything EQMacEmu sends that eqgame acts on is handled;
    the rest is in README's Left out (Packets EQMacEmu never sends).
    - **Notes:** eqgame's dispatchers (`CEverQuest::HandleWorldMessage` @004e829f and its second
      half `FUN_004ebe1c`; Ghidra's split-off copies of the tail, `FUN_004e9eca` and its kin, add
      none) take 253 opcodes; `ZoneSession` takes 164, 162 of them eqgame's.
    - **Done:** from earlier lists: `OP_ManaUpdate`, `OP_PlaySound`, `OP_DespawnDoor`,
      `OP_CancelSneakHide` (`CEverQuest_CancelSneakHide`), `OP_ShopEndConfirm` (the merchant
      window's Deactivate), `OP_BerserkStart` and `OP_BerserkEnd` (under 24), `OP_CorpsePosition`
      (`CEverQuest_HandleWorldMessage_FloorRelated_`: the spawn put there, stopped, and dropped to
      the floor), `OP_GMLastName` and `OP_GMNameChange` (the spawn's, and our profile's, surname or
      name, and the name over their head; they also set `EQ_Main`+0xe64, `DAT_007f9574`, not known),
      `OP_Charm` (30), `OP_SpellTextMessageStringID` (12), the boats' packets (39),
      `OP_RequestClientZoneChange` (`DoTeleportB`, refused while stance 102 or linkdead) and
      `OP_Illusion` (`do_change_form`: races 142 and 143 the nearest zone object's actor by
      `GetNearestActorTag`, else nothing and on us the SPA 0x3a buff off with 1371; a rider off and
      back on; the spell emitters onto the new actor's root), `OP_DeleteCharge` from the zone
      (@004dd106: the count off the slot's charges, the item gone with its last, 1390 for nothing
      there), `OP_Reward` (0x4080: each coin's line with "from" the giver, the purse, wave 0x8d),
      `OP_LevelUpdate` as eqgame takes it (only a level above ours, our spawn's level, wave 0x8b),
      `OP_Disarm`'s answer (24), `OP_ResetSkill` (`UpdateAbilityTimer`: mend's and hide's ready
      times, another skill's last use) and the charm's `OP_FreezeClientControl`,
      `OP_UnfreezeClientControl` and `OP_ReturnClientControl` (stance 102 and back, 1394).
    - **Not checked:** all six checked on replay (`frontend_preview ... packets`), none live.
    - **[UNCHECKED]** **Left over from those:**
      - **Done:** `OP_LevelUpdate`'s highest level reached (PCData+0x1360, the profile's `level2`
        @4964: `ZoneProfile::highest_level`, counted in `Skills::HasSkill` and `EQ_Character::Skill`)
        and `CSkillsSelectWnd::Refresh` (`Abilities::RefreshSelect`). `EQ_Character::Skill`
        (@004b8efd) as `GameValues::Skill`: not for a GM, held to `GetSkillLimit` (@004efa1a,
        `Skills::LevelLimit`) at our level or up to two past it to the highest reached, and to the
        race's own level at the least; a buff's SPA 122 on that skill takes its percent off; under
        252 the worn items' and the cursor's lockpicks' mods, to 252. The control packets:
        `OP_ReturnClientControl` lets the waits go (`FrontEnd::ReleaseZoneWaits`: each window's
        count of `DAT_007d0254` and `DAT_007d0258`), 0x40be's freeze with `DAT_007cf1e4`
        (`ClientControl` 3, `m_frozen_silent`), and `DoMainLoop`'s position without control of
        ourselves (`ZoneSession::UpdateMode`: frozen, every 300 ms on the second's flag; knocked
        out, dead or 0x40be's freeze, none).
      - **Not checked:** the stance our model shows frozen, a charm live, the waits let go, and the
        position updates while frozen or knocked out.
      - **Notes:** StunnedState 2 is read only as under 3 (`ApplyDamage` and `DoPassageOfTime` knock
        us out at 0 HP) and over 0 (0x406e, `OP_GMGoto`, which EQMacEmu only receives).
        `OP_Reward`'s giver is looked up among the spawns by id; eqgame's `trimName` of it is our
        `DisplayName`. A level lost isn't shown until the next profile, as in eqgame (it drops the
        packet).
    - **[OUT]** **Sent by EQMacEmu, handled by eqgame, dropped here** (found by matching the
      packets the server builds against `ZoneSession`'s cases):
      - **Notes:** `OP_MultiLineMsg` (0x4014): the text a line at a time (`ParseNextLine`), color 10
        in the old UI; the new UI's path (color 0x145 at `LAB_004ecdca`) isn't traced. In practice
        EQMacEmu never sends it: only the zone's `ServerOP_MultiLineMsg` case builds one, and
        nothing in the server makes a `ServerOP_MultiLineMsg` (world only passes it on).
      - **Notes:** `OP_SetTitle` (0x40d4, MSG_GRANT_TITLE, @004e45eb): eqgame reads a name at 0, a
        title at 0x80 and a flag at 0xc2, and copies the title into our profile; EQMacEmu sends 8
        bytes {is suffix, spawn id} for an AA title or suffix to the others in the zone
        (`SetAATitle`, `SetTitleSuffix`), which means nothing to it, and an empty one to us when a
        tradeskill skill-up opens a title (`NotifyNewTitlesAvailable`), which eqgame reads with no
        size check. Our titles come from the AAs (28); nothing to do unless the server's packet
        changes.
      - **Notes:** `OP_MoneyUpdate` (0x4008): in eqgame, coins picked up off the ground
        (`EQMoneyList`, 11); EQMacEmu builds one for a trader's sale and never sends it (33).
      - **Left out:** a GM's `OP_PetitionCheckout` and `OP_SoulMarkUpdate`, whose windows TAKP's UI
        files don't have (36).
    - **[DONE]** **Sent by EQMacEmu with nothing for eqgame to do.** Checked against all of eqgame,
      not only the dispatchers; nothing to do:
      - **Notes:** no case: `OP_TradeReset` (0x4010, empty, after every trade that ends or is called
        off: `SendCancelTrade`, `FinishTrade`'s) and `OP_ZoneInAvatarSet` (0x406f, 1 byte, at every
        zone entry after `OP_SendExpZonein`); neither opcode is anywhere in eqgame. `OP_GuildRemove`
        (0x4119, to the guild, and only when `Handle_OP_GuildRemove`'s `SetGuild` fails); eqgame
        only sends it (`CEverQuest_GuildRemove`). `OP_PetitionRefresh` (0x4011, to GMs); eqgame only
        sends it (`CPetitionQWnd::Activate`, `DoMainLoop`). `OP_FaceChange` (0x4225, passed on to
        the zone by `Handle_OP_FaceChange`); eqgame only sends it (`CFacePick::WndNotification`).
      - **Notes:** an empty case: `OP_DuelAccept` (0x415d), passed on to the challenger by
        `Handle_OP_DuelAccept`.
    - **[UNCHECKED]** **`OP_Illusion`'s leftovers:**
      - **Done:** `GetNearestActorTag`'s list as `s3dGetWorldVisibleActorList` makes it: the place's
        region's PVS (0x22, `s3dDecodePVSForRegion`: `WldFile::ReadRegionMap`,
        `ZoneRegions::VisibleRegions`), the regions whose sphere reaches, the objects in them
        (`ZoneView::NearestActorTagAt`). `SetHeights`' `ModelHeightOffset` 0.1 for races 142 and
        143 (`render::ModelHeightOffset`): the server's z on the object's foot, ours, a spawn's and
        `PlayerMovement`'s.
      - **Done:** an object's regions as `t3dUpdateTouchedRegions` (@10001000) puts it in them: a
        placement with 0x200 (`WldPlacement::flags`, `t3dCreateActorEx`'s 0x10000000) whose sprite
        is a mesh by its box (`calculateBoundingBox`'s least and most vertex, the 8 corners in
        place: `ZoneObject::box`, `corners`; `updateActorRegionCollisions` @10008b60,
        `ZoneRegions::RegionsTouched(corners)`), the rest, a skeleton's too, by the scaled sphere
        (`updateRegionCollisions` @100087d0). 91% of TAKP's placements have 0x200; the corners are
        kept only for types 7 and 8 (1.3 ms of Emerald Jungle's load). `parser_tests`'
        RegionsTouchedByABox and ZoneObjectsCarryTheirMeshBox.
      - **Done:** `do_change_form`'s old (`spells.eff`) clouds on the spawn's bones go with the old
        actor (`t3dDestroyHierarchicalSprite`), the sprites and the clouds on the floor stay
        (`SpellEffects::ChangeForm`, `parser_tests`' FormChangesTakeTheCloudsOnTheirBones).
      - **Not checked:** an illusion taking an old effect's clouds, live.
      - **Not checked:** an illusion into a tree or a lantern live with the PVS and the new height,
        and the box's picks against the TAKP client: offline, Oasis' safe point keeps
        `ISLANDPALM1_ACTORDEF` for 143 and refuses 142; Qeynos' safe point gives 142
        `RUG3_ACTORDEF` by the box where the sphere gave `CRATEA_ACTORDEF`.
      - **Notes:** a dwarf's, halfling's or gnome's z + 1 going to another zone (`DoTeleportB`)
        isn't sent anywhere and isn't ours.
    - **[OUT]** **What eqgame handles and EQMacEmu never sends**, or never in a form eqgame can use:
      README's Left out, Packets EQMacEmu never sends, has each one, what eqgame does with it and
      what EQMacEmu does instead. Worth a look only if the server starts sending one.
40. **[UNCHECKED]** **Camping** (`FrontEnd::StartCamp`, `CampPassageOfTime`, `ZoneSession::Camp` and
    `CancelCamp`).
    - **Done:** `CEverQuest_Camp` (@00530c7b)'s checks (frozen, mesmerized 12368, not sitting 12291,
      mounted 12292), /camp again calling it off (12290), `ChangeStance` calling it off, and
      `DoPassageOfTime`'s interruption (12683) and countdown (12684). /camp's "desk" and "server"
      (`DAT_007f95bc`: `ZoneSession::SetCampTo`), sent as `OP_Camp`'s u32, and the game ended
      (0xca) as such a camp ends; `DoMainLoop`'s `OP_SaveOnZoneReq` and `OP_DeleteSpawn` after
      `OP_Logout`.
    - **Not checked:** /camp desktop and server, and the save after `OP_Logout`, live.
    - **Notes:** `CEverQuest_Camp`'s `DAT_0079875c` (our HP) and `DAT_00798744` are written and
      never read.
43. **[PARTLY]** **The front end's other screens** (eqmain.dll's `new_dll_main` @10025300).
    - **Notes:** the start screen's CREDITS and server select's NEWS say "not implemented"
      (`SISATEXT_NOT_IMPLEMENTED`).
      (ACCOUNT is our SINGLE PLAYER, 45; the TAKP folder and login server are set in our setup
      panel.)
    - **[TODO]** **Credits** (`displayCreditsScreen` @10021eb0, `processNextCreditLine` @10021df0,
      the folder's `credits.txt`).
    - **[PARTLY]** **Options**: ours, not eqmain's (`handleModelPreferencesOptionsScreen` @1001e620
      and `ShowGraphicsAndMemorySettingsDialog` @1001fc80: the Luclin models by race and sex, the
      texture and memory settings; README's Custom changes).
      - **Done:** the start screen's OPTIONS opens `OptionsScreen` (`frontend/options_screen.*`):
        every Gnomebrew.ini key the settings table (`frontend/settings_file.*`: page, control,
        label, restart, heading) places, on six pages: the in-game Options window's General,
        Display, Mouse and Filters (its controls' keys in its order, then eqgame's keys it has no
        control for), Gnomebrew (ours) and Debug; the hovered key's `[section] key` and comment
        (each says its values and `Default:`) as help, Save, Cancel and Reset page. Save writes the changed keys, reads back what the front end keeps
        (`FrontEnd::LoadSettings`, `ReadConfigSettings`), changes the login server, VSync, the
        resolution and character select's models at once, and asks to restart for the rest.
        `parser_tests` (SettingsTablePlacesEveryKey) and `frontend_preview ... --options` check it.
      - **To do:** the same screen from the game (a button on the in-game Options window, or a
        command), where the restart keys and the keys the game writes as they change (the Display
        page's, /filter's) need the zone's state applied too, not only `LoadSettings`.
      - **To do:** decide on the Debug page (the debug menu's keys and RecordPackets; Single
        Player's test bundle moved to the Gnomebrew page's Single Player group): keep it, hide it behind a flag such as `--dev`, or drop it.
      - **Not checked:** on Windows: the Browse pickers (`PickPath`), the resolution switch through
        the host, and Save's restart.
    - **[UNCHECKED]** **Server select's banner** (`BannerTicker` in `frontend/widgets.*`).
      - **Done:** the login server's `OP_LoginBanner` (0x52) running through `sbanner.bmp` over the
        top of server select, as `displayUIBanner` (@100012d0), `initializeBannerAnimation`
        (@10001240) and `updateUIBannerAnimation` (@10001300) do it: 1 pixel each 10 ms, stopped
        while a dialog's up. `parser_tests`' BannerTickerRunsAndRepeats; checked in the preview
        against EQMacEmu's login server ("Welcome to EQMacEmu", its default with no `ticker` in
        `login.json`'s `worldservers`).
      - **Not checked:** on Windows: its speed and the bold Arial against the TAKP client.
    - **[TODO]** **News**: server select's NEWS button.
      - **To do:** the folder's `eqnews.txt` in a scrolling text box (`new_dll_main`'s state 5,
        `displayTextWithScrollbar` @100268b0: `news.bmp` with `txnews2.bmp`, the text at (52, 74),
        530x326, the scrollbar at (613, 61), OK).
      - **To do:** the same screen by itself before server select when `eqnews.txt` has changed
        (`checkAndDisplayNewsUpdates` @10026af0: the sum of its characters kept in `equchk.txt`).
      - **Left out:** the account news (`displayAccountNewsScreen` @10019f90, `processNewsItems`
        @1001a1b0): asked of Sony's login server (0x39); EQMacEmu's has none.
    - **[OUT]** **The login server's chat** (`handleChatInterface` @1001bc40): chat channels for
      before a server is picked, on a chat server of Sony's, from server select's CHAT button; EQMacEmu has none (README's Left out).
    - **[OUT]** **The splash and the intro** (`displaySplashScreen` @10021820, `playIntroVideo`
      @10025db0 with `processSmackVideoFrame`, `displayLicenseAgreements` @100267a0), the adapter
      and language pickers (`displayAdapterSelectionScreen` @1001c8d0,
      `displayLanguageSelectionScreen` @1001cba0): not wanted (README's Left out).
    - **[OUT]** **Sony's account screens** (registration, billing, the expansion upgrades, the PIN
      and password changes, voting): nothing to do against an emulator.

## Rendering / presentation

9. **[UNCHECKED]** **Nameplates** (`frontend/name_sprites.*`, eqgame's name sprites).
   - **Done:** lit as renderNameTag does (the world's ambient light +0.4, `NameSpriteLit`), on the
     animated head point (DagHeadPoint, renderSceneHierarchy's lift) and depth tested pixel by pixel
     in the 3D pass (`ZoneView::DrawNameSprites`). A Bazaar trader's "Trader " (5503) in the Bazaar,
     in place of an AA title, and its 0x40ffff (SetNameSpriteState, SetNameSpriteTint). The names
     SetNameSpriteState hides: a skeleton (race 60, no owner) in 16, it, a gargoyle (29), a mimic
     (52) or race 280 in 33 or 38, race 244 always (`ZoneView::SpawnAnimation`). Character
     select's on the head point as Render left each model animated, lifted as the zone's
     (`NameSpriteHeadPoint`, `CharacterSelectView::AddNameTag`), its first line's middle there.
   - **Not checked:** the hidden names live (no skeleton, gargoyle or mimic lying about was
     recorded).
   - **Done:** a recording starts with the world's `OP_GuildsList` (`ZoneSession::SetGuilds`), so
     a replay names the guilds (`parser_tests`' RecordingStartsWithTheWorldsGuilds); recordings
     made before have none. Character select's names are drawn in the scene as the zone's
     (`DrawNameLines`, `CharacterSelectView::SetNameSprites`): depth tested, lit by the room.
   - **Not checked:** character select's names on Windows and with real text (checked with
     `scene_preview --name`'s bar: no font on the build machine).
   - **Left out:** Zeal's raid shownames isn't the base client's. An HP bar over heads isn't
     eqgame's; leave it to an option if ever.
   - **Notes:** a 1-2 pixel size difference from the TAKP client was reported, and is accepted as
     is. Ruled out from the decompile: `renderNameTag`'s deferred path
     (`t3dDeferCachedNameTagTextW`, drawn by `renderFormattedText`) stretches font 5's glyphs into a
     rectangle sized from `calculateStringDimensions` (the text extent and the font's height, the
     same `+0x84` the stretch divides by), so a texel is 0.05 units as ours, with the same 20 unit
     nearest and the 1 unit lift. What could still differ: the rectangle's corners truncated to
     whole pixels (`__ftol`, a pixel at most), our lens against eqgfx's, and GDI's glyphs against
     ours; pinning it down takes the TAKP client and ours at the same resolution, spot and
     distance, screenshot against screenshot.
10. **[DONE]** **Target indicator**, as eqgame does it.
    - **Done:** the target's name flashes from white back to its color.
    - **Notes:** the client of this era had no target ring and no hover highlighting.
11. **[DONE]** **Ground spawns and dropped objects** (`frontend/ground_items.*`, `ZoneView`'s
    ground items, `CharacterModels::BuildItem`).
    - **Done:** what's on the ground (OP_GroundSpawn's EQItemList) drawn from its item model on the
      floor under it (IT63 for a missing one, CreateActor's sizes for the tradeskill containers; its
      particle clouds are ours, kept on purpose: README's Custom changes), a click on it within 20 picking it up (OP_ClickObject) or opening a
      tradeskill container (OP_ClickObjectAction), an item on the cursor clicked onto the ground
      dropped (the confirmation dialog, DropHeldItemOnGround), and what the zone takes away (its
      OP_ClickObject). Checked live: the zone's ground spawns and forges drawn, a drop, the forge
      opened and closed. /fastdrop sets whether a drop asks first (`FastDrop`). Clicks follow
      GetClickedActor (the nearest model triangle under the cursor) for spawns, our model, ground
      items and doors alike (`ZoneView::Pick`).
    - **Done:** CreateActor's models from the zone's _obj.s3d and the `_chr` files too
      (`CharacterModels::BuildGroundItem`; the server's data has none that would show).
    - **Done:** CreateActor's collision volume: an item or object is solid when its definition and mesh
      say so (`WldFile::ActorCollides`, `MeshCollides`, `ZoneScene::SetGroundItem`). The tradeskill
      containers' meshes have none, so they're walked through, as in eqgame. Checked by `parser_tests`
      (GroundItemsAreAsSolidAsTheirModels) and in a zone with one put under us (`... verify`, `drop`).
    - **Notes:** `RED_BLOB_ACTORDEF` is in gequip.s3d with IT63, so it's never needed. CreateActor has no
      light argument, and no actor definition has a light: a lit item on the ground lights nothing.
      EQMacEmu cuts a dropped item's actor name to 15 characters, so IT10000 and up show as bags and
      none of the solid ones comes up there. my-eqmac-server sends it whole.
    - **[OUT]** **Coins dropped on the ground** (DropHeldMoneyOnGround: OP 0x4007 with an EQMoneyList,
      which EQMacEmu has no handler for): not to be brought over (README's Left out).
12. **[DONE]** **Spell visuals** (`frontend/spell_casting.*`, `frontend/spell_effects.*`,
    `render/spell_particles.*`).
    - **Done:** for anyone's casting as the zone shows it: OP_BeginCast's "begins to cast a spell"
      (CEverQuest_StartCasting), the caster's CastingAnim and the effect on the target from
      OP_Action (EQPlayer::TriggerSpellEffect), the landing text and the target's TargetAnim from
      OP_Damage (CEverQuest_ReportSuccessfulHit), and the Luclin particle effects (SpellsNew.eff
      stages 0 and 2, spellsnew.edd emitters, eqgfx's CParticleSystem) on the caster's and target's
      bones, or the older `spells.eff` effects (gequip's sprites circling the target and eqgfx
      particle clouds) for the spells without a SpellsNew.eff record (the debug menu's "Luclin spell
      effects" off gives every spell its old one, as eqgame without SpellsNew.eff), the old sprite
      flashes' lights and the stages' sounds (game sounds; the debug menu's Sound section lists
      them), and missiles (OP_Projectile, `frontend/missiles.*`: bolts, arrows and thrown weapons
      with their models, lights, the caster's animation and a spell's stage 1 on them, the old
      spells.eff one too: its sprite going with the missile and its emitters as `DoParticleEffect`
      places them for a missile), and a missile whose model is a gequip blit-sprite actor (`GENC00`,
      `GENW00`) drawn as that sprite (`SpellEffects::DrawActorSprite`).
    - **Done:** `MoveMissile`'s checks on a spell set down still (kind 9): a Sentinel's (SPA 76)
      every 2 s, each moving spawn within 2.5 times its AE range that can see it named
      (`EQMissile::HitActor` @00503057: "You have triggered your sentinel.", "%s has triggered your
      sentinel.", 0x108; `Missiles::SetDown`, `SpellInfo::aoe_range`). Checked on a replay with an
      injected Sentinel (`frontend_preview ... fall`).
    - **Notes:** the other spells' check (us every 3 s within the AE range) ends in `HitActor`, which
      does nothing for the zone's missiles (`EQPMInfo`+0x300 is set only on `DoAttack`'s own).
      Upstream EQMacEmu never sends a kind 9 spell missile (`SE_Sentinel` does nothing; its bolts
      come as kind 28, IT68, through `Mob::ProjectileAnimation`, GameLogic.md "Missiles");
      `../my-eqmac-server` sends the caster a Sentinel's (kind 9, the spell, IT68, still at the
      target), checked live (`#cast 299`).
    - **Notes:** our own arrows and throws come back from the zone as OP_Projectile (EQMacEmu sends
      them to the shooter too); DoAttack's own EQMissile is only for a shot with no target, which
      `CanIHitTarget` stops online.
    - **[DONE]** **The emitters the zone ends or starts** (OP 0x4265 to 0x4267, which this server never
      sends).
      - **Done:** 0x4265 ends a spell's on a spawn (`t3dParticleSystemDestroyTaggedEmitters` @004e81ef,
        `SpellEffects::StopSpell`). Checked on replay (`frontend_preview ... slash`).
      - **Left out:** 0x4266 and 0x4267 (`DoParticleEffectNew` @004e8208), which nothing in the effect
        files can show (README's Left out).
13. **[PARTLY]** **The other camera modes F9 cycles through** (`ZoneView::CameraSetup`,
    `ToggleView`, `CameraKeys`, `MouseLookCamera`; `FrontEnd::LoadCameras`, `SaveCameras`).
    - **Done:** `CDisplay_ToggleView`'s five views with `CDisplay_default_camera`'s table, kept from
      zone to zone and the user cameras in `[Camera]`; `DoCamAi`'s overhead and user cameras;
      `ProcessControls`' zoom and six camera keys; `CEverQuest_procMouse` in those views;
      `SetViewAngle`'s lens per view (F9, the drunk's, `PrepareForRepop`), widened past 4:3
      (`render::LensFov`). SPA 87's lens as it lands (`HitBySpell`), back to the view's own as it
      fades (`RemovePCAffectex`), and its total as F9 comes back round to view 0. Views 1, 3 and 4
      kept out of walls by five lines side by side (`ZoneView::CameraReach`) for
      `s3dCollideSphereWithWorld`'s sphere. Both views start at 0.
    - **Done:** `DoCamAi`'s `GetEnvironment` of the camera's region (`DAT_0063b7c8`) and the fog in
      water, lava and slime it gives `SetAmbientLight` and `SetTimedFog` (`FogInLiquid` in
      `frontend/day_light.*`, `ZoneView::SetCameraFog`).
    - **Done:** `procMouse`'s caps on a horse and at a rowboat's helm (`ZoneView::Turn`,
      `MouseLookPitch`): the frame's mouse turn held to a heading speed of 8 (race 216) or 3 (race
      141, the boat turned, not us) times the frame's ticks, the keys' top speeds; no pitch from the
      mouse at the helm; the rider's pitch no lower than -64 (45° down) in first person.
    - **To do:** our chase camera isn't eqgame's view 2 (`DoCamAi`: the distance plus
      `ModelHeightOffset` behind along our heading, the eye plus the height, the table's pitch;
      `procMouse`'s up and down moving its height and looking at us; the camera keys on it;
      `HandleMouseWheelZoom`'s 2 off view 2's bearing as it zooms in). The wheel is Zeal's gliding
      zoom (`ZoneView::Zoom`) on purpose, not eqgame's instant 3 a frame; Zeal's pulling the target
      back in when the camera would be in a wall isn't (ours stops the camera at the wall and goes on
      out when it's clear).
    - **Not checked:** the fog in each liquid against the TAKP client (its numbers are the
      disassembly's, checked by `parser_tests`' FogInsideLiquids and drawn in `scene_preview`).
    - **Not checked:** the horse's and the rowboat's mouse turn live and on Windows.
    - **Left out:** mouse look's own rates in views 0 to 2 (`procMouse`: the frame's DirectInput
      count, `GetMouseInputData`, as a heading speed physics turns by for the frame's ticks, and
      pitched 1 of 512 a count). The turn a count gives grows with the frame's length, about 0.47° at
      30 fps, 0.23° at 60 and 0.10° at 144, so it's slow and uneven on today's frame rates. Ours turn
      0.6 of a 512th and pitch 0.25° a pixel, at any frame rate, scaled by the sensitivity over 4
      (README's Left out and Custom changes).
    - **Notes:** the chase camera, the wheel and mouse look look good as they are, and eqgame's view 2
      isn't to be brought over. What could still change about the chase camera isn't settled, so its
      To do above stays as it is.
14. **[UNCHECKED]** **Graphics options**, as eqgame with TAKP's eqw.dll and eqgame.dll has them.
    - **Done:** video modes (34) change the resolution in the game: `ChangeVideoMode`
      (`DeactivateMainUI`, eqw's 0x4644 as the host's `TakeVideoModeRequest`: the DIB,
      `D3d11Device::Resize` and the window; `CXWndManager`'s screen size with the windows left where
      they are, `ReadViewportSettingFromINI`, `ActivateMainUI`). The window as eqw's `SetClientSize`
      places it: framed and centered, or the whole monitor without a frame when the resolution is
      the monitor's; `[Display] FullScreenMode` (eqw's) and Alt+Enter in the game (eqgame.dll's
      `ProcessKeyDown` detour) stretch it over the monitor (DXGI's stretch, `StretchBlt` in
      software, the mouse scaled back). Level of Detail (`setLOD`, `s3dSetDynamicLOD(on, 1, 100)`):
      `isSpriteOutsideViewingDistance` (@10047c70) on the zone's placed objects, doors and spawns
      (`render::OutsideLodDistance`), off by default (`[Defaults] LevelOfDetail=0`; eqgame's is on);
      a radius of 0 (a spawn whose skeleton has none) never drawn past 400, as eqgfx's division by
      it. The draw distance is the clip plane (5).
    - **Done:** eqw's `[EqwOffsets]` `<width>by<height>X` and `Y` (in Gnomebrew.ini): the window put
      where it was for the resolution (`SetClientSize`: on the monitor under its middle, held on
      it; centered when there's none or it fails the sanity check), kept as it moves
      (`StoreWindowOffsets` on `WM_WINDOWPOSCHANGED`: not full screen mode or minimized). Ours has
      one window from the start screen on, at the game's resolution, so eqmain's `LoginX` and
      `LoginY` aren't used.
    - **Not checked:** `[EqwOffsets]` on Windows.
    - **Done:** the video modes window lists the modes again each time it opens, for the monitor
      it's on (ours: eqgame's Init runs once; README's Custom changes).
    - **Not checked:** the list after a monitor change, on Windows.
    - **Done:** additive surfaces aren't fogged (`flushSpecialEffects` @1006d820; `Material::fog`).
    - **Not checked:** distant fires and glows in fog, on Windows.
    - **Not checked:** the mip bias of -1 (GameLogic.md, Texture filtering) on Windows, against the TAKP
      client: distant ground and walls as sharp as its.
    - **Left out:** `s3dAdjustDMSpriteMeshDetail` (@100159b0), the mesh half of the dynamic LOD: a
      far mesh's progressive edge collapses (the 0x36 fragment's ops), coarser for 2001's
      hardware; ours draws meshes whole (README's Left out).
    - **Left out:** Gamma only does something full screen in eqgame (eqw's `EnableGammaRamp` hack
      aside): nothing.
    - **Done:** anisotropic filtering and anti-aliasing (`Anisotropy`, `AntiAliasing`; ours, README's
      Custom changes).
    - **Not checked:** both on Windows: the shaders compiling, leaves and fences, name tags still hidden
      behind walls, changing them on OPTIONS, a video mode change.
15. **[UNCHECKED]** **Screenshots** (`frontend/screenshot.*`, `FrontEnd::SaveScreenshot`,
    `D3d11Device::Present`'s capture).
    - **Done:** ExecuteCmd 78 says eqstr 12374 and `CaptureScreenshot` (@004aa6d1) writes the frame
      as `EQ%06d.bmp`, the next number free, next to our exe.
    - **Not checked:** the Direct3D capture isn't checked on Windows (the software frame's is, in
      the preview).
21. **[UNCHECKED]** **Luclin player models** (`render/character_model.*`).
    - **Done:** `UseLuclin*` in Gnomebrew.ini picks them per race and sex (off by default; read by
      `ReadLuclinModels`, `frontend_preview`'s Gnomebrew.ini modes too), loaded in
      `CDisplay::InitWorld`'s order and rules, the zone's `_chr` files searched after the globals
      (the world keeps the first definition of a name, `CharacterModels::AddZone`); their variant
      tracks (by what they hold, `SetAnimVariation`) and source models, the `_LAYER` textures,
      faces, eyes (`CDisplay_SetEyeMaterial`), the Vah Shir's fur by face, robes, and the helm,
      tunic, robe, shoulders, gauntlets, belt, boots, hair and beard as item models on their point
      bones (`CDisplay_SetDefaultITAttachments`, `SetFHEB`) playing the body's tracks
      (`UpdateAttachmentAnimations`). They never take the old models' `Global<n>_amr` Velious
      textures, even with `LoadVeliousArmorsWithLuclin`; they wear what those stand in for
      (`BodyMaterial`). Unset hair (eye color 0xff) gets `SetDefaultFacialFeaturesByFace`'s defaults
      from `CreatePlayerActor`. `PlayAnimationTrack2`'s Luclin speeds (`render::AnimationRate`, for
      the spawns and our own model): idles, sitting down and getting up, and a woman's walk at half
      speed, socials at three quarters, at the normal speed; a woman's walk at three quarters of
      another speed; a skeleton's walk and run at half in variant A.
    - **Not checked:** the Luclin speeds against the TAKP client (unit tested only:
      `parser_tests`' AnimationRates).
    - **Done:** a body slot's material of 200 and up (`CDisplay::HandleMaterialEx`): plate, with
      IT<material> on a Luclin model's chest (`CDisplay_UpdateItemSlot2` hangs no other slot's).
      Checked by `parser_tests` (ItemsOverPlateAndOnTheGround).
    - **Not checked:** one of those materials, live (nothing the test characters wear has one).
    - **Left out:** `CDisplay::InitWorld` setting `AllLuclinPcModelsOff` itself under 129 MB of memory,
      and `ShouldLoadNewPcModel`'s expansion flags (`DAT_007cf1f0`/`f4`, always on with TAKP): the
      ini keys alone pick the models (README's Left out). The start screen's OPTIONS (ours, 43) sets
      them.

22. **[UNCHECKED]** **Player collision**, as `CDisplay::MovePlayer` does it
    (`frontend/player_movement.*`, `ZoneScene::SphereHit`).
    - **Done:** the actor's sphere (`CreatePlayerActor`'s radius) lifted by the step height sweeps
      the move and slides once more along the surface, then `GetPlayerFloorHeight`'s sphere drop and
      `PutPlayerOnFloor`; `DoFloorCheck` finding no floor keeps the last one (ActorInfo's Z,
      `PlayerMovement::m_floor_z`), the feet held up at it or falling to it. `CanIFitHere`
      (`PlayerMovement::CanIFitHere`), its floor check on a horse too.
    - **Done:** `CDisplay::CheckForUnderFloor`'s underworld (`NewZone_Struct`'s at 504,
      `ZoneInfo::underworld`; `ZoneView::TakeUnderWorld`, `FrontEnd::UnderTheWorld`): the Plane of
      Sky's teleport index 11 (`FrontEnd::DoTeleport`), else `OP_SafePoint`, eqstr 1279 and
      `CDisplay_MoveLocalPlayerToSafeCoords` (@004b459c, `ZoneView::MoveToSafePoint`: still, off the
      boat and the ladder, the Eye of Zomm on a boat with us). Checked on a replay
      (`frontend_preview ... fall`).
    - **Done:** `CanIFitHere`'s room: three times the `ModelHeightOffset` for a ridden horse, and
      SetHeights' EQPlayer+0xf8 (0.75 of it, races 36 and 91). `GetPlayerFloorHeight`'s start outside
      every region is no floor, and MovePlayer undoes a move whose lifted center is outside them
      all. `MoveLocalPlayerToSafeCoords` leaves `Position.z` at the safe point's and the frames fall
      to the floor (`PlayerMovement::PutAt`). `MovementSpeedZ` held to -1 when a move didn't change
      our height. A ridden horse's own collision callback (`LAB_004b3848`) only leaves out its
      Rider, which isn't solid here anyway.
    - **Not checked:** live: falling under a zone's underworld (the replay check moved us there),
      the Plane of Sky's index 11, and walking off where there's no floor; a ridden horse under a
      low ceiling, the region checks at a zone's edges, and the fall from a safe point.
    - **[UNCHECKED]** **Flying and levitating** (`PlayerMovement::SetLevitation`, our
      `Self().fly_mode` as `LevitationState`).
      - **Done:** the zone entry's `flymode` and `msg_stat_change`'s SpawnAppearance 0x13 (GM
        `#flymode`, a levitation refused in a zone; another spawn's too), Levitate, RemovePCAffectex
        and IDied setting it; `process_physics`' no-gravity branch (0.625 kept, 0.8 of the push,
        the pitch flying us up and down), its levitating branch (no rising by the pitch out of
        water, water's damping, the sink past 15 over `FindZoneTopZ`) and the bob
        (`LevitationMovementCounter`, size 16, modifier 0.1). Before, the 0x13 was dropped and a
        levitation only took gravity away.
      - **Not checked:** live against the TAKP client: `#flymode 1` and 2, a levitation's bob and
        its sink off a ledge, levitating in water, and flymode 3.
    - **[UNCHECKED]** **Ladders** (`PlayerMovement::GetOnLadder`, `ZoneView::ClickLadder`,
      `CDisplay::GetOnActor` @00504202 and the climb's state 6 in process_physics and MovePlayer).
      - **Done:** the climb (ActorInfo+0x189 6) over as soon as process_physics moves us 0.001 on
        any axis (MovePlayer, before its collision), so GetOnActor's push ends it the next frame and
        we go down the ladder; a ladder clicked by its mesh (`t3dGetClickedActor`:
        `ZoneObject::triangles`, `RayHit`), not its bounding sphere.
      - **Not checked:** against the TAKP client: getting on from beside a ladder's top and the drop
        down it (fall damage and all); checked with `PlayerMovement` on South Qeynos' LADDER14.
      - **Notes:** `CDisplay_IsCollisionValid` takes a zone object (user data under 0x11) as solid,
        so the ladder's own mesh stops the push. `ProcessAnimation`'s climb (23 by MovementSpeedZ
        while 6) is never reached: still, the idle branch comes first; moving, the state is gone.

38. **[UNCHECKED]** **Mounts** (`frontend/mounts.*`, `ZoneView::SetMounts`,
    `PlayerMovement::SetMounted`, `SpawnActor::Ride` and `Drive`).
    - **Done:** the zone's horse (race 216, `<rider>`s_Mount00`) taken by its rider
      (`MakeRiderMountUp` @0051fcf5, ProcessAffects' SPA 113 retry), `MountEQPlayer` (@0051fd83)
      with the old models' quirk (no Luclin player model: the horse only gets its Rider; an old
      model's or an untextured horse's attach fails, with eqstr 5524 and the buff off for us) and
      the horses UpdatePlayerVisibility never draws; riding: the rider on the horse's `RIDER_DAG`
      playing P09 or L10, another's horse moved by its rider's updates (`ProcessUpdateStats`), ours
      by our movement (`SetAccel`'s acceleration, turns of 8, no jumps, snares only, the camera at
      0.85), the buff off as its head changes water; `Dismount` from /dismount, feign death, sitting
      refused, a horse or rider going (`Dismount2`), and an illusion (`do_change_form`: off, then
      the horse's `MakeRiderMountUp`, refused for a form with an old model); the mount's hunger
      messages, fall damage, spell book and targeting. Checked through replays of our horse (each
      model setting) and another player's. A ridden horse follows its rider's visibility
      (`UpdatePlayerVisibility`, see 47) and height (`EQPlayer::ChangeHeight`: its model built
      again at the rider's new size).
    - **Done:** MountEQPlayer's levitation (`SetNoGrav` on our horse: FrontEnd's
      `m_horse_levitation`, msg_stat_change's 0x13 on us too).
    - **Done:** MountEQPlayer's `AttachedEntity` branch (a horse got onto aboard a boat comes to its
      rider), and the boat carrying a horse and its rider, ours and others' (`ZoneView::UpdateSpawns`),
      with our own `AttachedEntity` riding. Checked live on a docked ship (mounting, riding, getting
      off) and on replay with it sailing and turning (`frontend_preview ... boats`, `$GB_LUCLIN`).
    - **Not checked:** another player riding on a boat, and taking a rowboat's helm from the saddle
      (eqgame's `RightClickedOnPlayer` goes by our `AttachedEntity` alone, so it lets us).
    - **Not checked:** a rider's visibility and height carried to its horse, live.
    - **Done:** the horse's swim: level (`process_physics` zeroes an NPC's `Pitch`), swim-jumping
      forward as with `PlayAnimationTrack2`'s `Pitch` 64; the swim skill's speed counts for it.
      `IsCharacterMeditating` (`FrontEnd::IsCharacterMeditating`, for `DoMeditation`).
    - **Not checked:** the horse's swim and swim jump live.
    - **Left out:** MountEQPlayer onto something not race 216 (its `DagRightPoint`):
      `MakeRiderMountUp` wants a 216, and every mount in TAKP's `spells_en.txt` is one in the
      server repo's `horses` SQL.
    - **Notes:** the right button on a horse is any NPC's (`RMouseUp`, `RightClickedOnPlayer`: no
      horse branch). `PlayAnimationTrack2`'s -25 pitch clamp is for a pitched horse actor, which ours
      never is. The riding skill's `EQ_PC_CheckSkillImprove` is empty in this eqgame.
    - **Not checked:** against the real client: how high the rider sits (the rider's model root on
      the `RIDER_DAG`, scale 1) and the camera there (our eye 0.85 up from under the saddle).
39. **[UNCHECKED]** **Boats** (`frontend/vehicle.h`, `ZoneView::UpdateSpawns`, `UpdateBoatShapes`,
    `PlaceOnVehicle`, `SteerBoat`, `PlayerMovement::Vehicle` and `Carry`, `SpawnActor::Carry`,
    `ZoneScene::SetActor`, `CharacterModels::BuildStatic`, `FrontEnd::VehiclePassageOfTime` and
    `FindMyVehicle`).
    - **Done:** the boats' mesh actors (`SHIP`, `LAUNCH`, `GSP`, `BOAT`) drawn and solid
      (`CDisplay_IsCollisionValid`), the one under our feet our `AttachedEntity` (`DoFloorCheck`),
      `vehicle_premove` and `vehicle_postmove` carrying us and the spawns on it, `OP_BoardBoat` and
      `OP_LeaveBoat` and the profile's boat (`DoPassageOfTime`), zoning in onto it (`DoMainLoop`,
      `IFoundMyVehicle`'s `MSG_LOCATE_VEHICLE`, `MoveLocalPlayerToSafeCoords`), `msg_vehicle_reset`,
      and a race 141 boat's helm (`OP_ControlBoat` from the right button and `ProcessControls`, the
      zone's yes and 1407, steering it with `MovePlayer`'s race 141 branch, its `OP_ClientUpdate`
      with its id). Checked on replay (`frontend_preview ... boats`): a Lake Rathetear rowboat stood
      on, steered and turned, and a Stormbreaker (`#npctypespawn 770`) zoned onto.
    - **Done:** `SetHeights`' race 141 levitation and `process_physics`' levitating branch for it
      (`BoatLevitation`, `CDisplay::FindZoneTopZ`: sinking to 0.4 over the water's top, and the
      bob), ours steered too. `SavePC` and `SavePCForce` keep `ZoneEnter` in the boat's frame on one
      (`ZoneSession::PrepareSave`, `ZoneView::ToVehicleFrame`), the boat cleared when its spawn isn't
      found. `IFoundMyVehicle`'s answer 0x40a2 (`MoveToZone` with `vehicle_xfr`, type 2) and its
      wait (the loading screen held, no movement or updates, saves keep `ZoneEnter`). Checked on a
      replay (`frontend_preview ... vehicle`) and with `scene_preview --npc 141` on Lake Rathetear.
    - **Not checked:** live: a save on a boat and coming in on it in the next zone, and a rowboat's
      bob and sink.
    - **Notes:** the chase camera goes through a boat as eqgame's does (`DoCamAi`'s collision,
      `LAB_004b3926`, passes over every `EQPlayer` actor). EQMacEmu never answers
      `MSG_LOCATE_VEHICLE`, so the wait always runs out to the safe point there.
    - **Notes:** `vehicle_premove`'s matrix is the boat's heading and `ViewActorPitch`, but a boat's
      pitch is always 0 (`UnPackNetPlayer` zeroes it and nothing that moves a spawn sets it), so
      our carry by the heading alone is the same.
    - **Done:** `msg_vehicle_reset` (@004de593, `ZoneView::VehicleReset`) and
      `MoveLocalPlayerToSafeCoords` move `pinstCharSpawn` too when it's on a boat (the Eye of Zomm we
      walk) or has a Rider (our horse, which is our movement); a boat we steer has nothing under it.
    - **Done:** `RealRender_World` runs `pinstCharSpawn`'s `AttachedEntity` first, every frame, and
      holds its z (all but race 141; `SpawnActor::HoldAsOurBoat`).
    - **Done:** the spawns on a boat out of our reach are carried: it's solid too while any spawn near
      enough the camera to be moved is by it (`ZoneView::UpdateBoatShapes`). Checked live (a kerran
      in a rowboat 900 away in Erud's Crossing).
    - **Done:** `CreatePlayerActor`'s stand-in when the world hasn't the race's actor:
      `HUF_ACTORDEF` for a woman, else `HUM_ACTORDEF` (`StandInTag`; race 75 is only the Luclin
      elementals' own fallback), so a gender 0 launch (`LAUNCHM`) is a human, as in eqgame.
    - **Not checked:** live: a ship sailing its grid with us on it (none were up on the test
      server), the trip's `MovePC` and coming in on the next zone's boat, and the zone's answer to
      taking a helm.
41. **[UNCHECKED]** **Doors and switches** (`frontend/zone_doors.*`).
    - **Done:** clicking, moving, sounds, and keys and lockpicks on the cursor
      (`CEverQuest_ClickedSwitch` @00547034, `FrontEnd::WorldClick`), walking onto one
      (`EQPlayer::TouchingSwitch` from the floor check's `CDisplay_IsCollisionValid`: type 35's
      chance, pressure plates, teleporters by `msg_teleport_index`'s `<zone>_tp.txt`, traps'
      IWasHit; `ZoneDoors::Touching`, `FrontEnd::SwitchTouched`), the invisible switches in the
      scene (54 and 57 floors), the particle switches (53: by the hour,
      `UpdateDoorStateBasedOnWorldTime`, and their spells.eff effect at the switch) and
      `CDisplay_IsCollisionValid`'s floors for our floor drop (`ZoneDoors::PlayerFloor`: not 0..7,
      the swinging doors, which swing through us, nor 60..77, portcullises and gates, nor plates and
      traps; the lifts are 54 and 59).
    - **Done:** riding, switches are touched as on foot (`RealRender_World` runs MovePlayer on the
      horse, then on us, from the saddle), the reach counting the sweep's radius. The teleport table
      is one for the zone lines (`GetTPCoordsFromIndex` @0052459f) and the teleporters, and
      `OP_SendZonepoints` fills it (`ZoneDoors::Teleport`), so teleporters go by touch. Checked live,
      riding and on foot, with a plate and teleporters put under us (`frontend_preview ... verify`,
      `door`).
    - **Done:** the particle switches go back to their resting state (`CDisplay_ProcessSwitches`),
      which is what starts character select's (23).
    - **Not checked:** one of the zone's own plates or teleporters walked onto live.
    - **Left out:** type 56's 0x410f (MSG_REQ_HOUSELOCK) is Sony's housing: nothing to do.
    - **Notes:** `EQSwitch::InitializeSwitchColors` (@005214f2) runs only for a switch made from
      nothing, which nothing in eqgame does.
42. **[UNCHECKED]** **Scenery and model odds and ends**, found in the decompile and not ours:
    - **[DONE]** **`CDisplay::ReplaceSpecialCloakMaterials`** (@004a0d05, from
      `CDisplay_SwapMaterial` as a robe comes off): `CLK??06`..`CLK??09` back to `CLK` + the
      actor's tag + the rest, the Erudite hoods' `CLKERM06`/`CLKERF06` (`<tag>HE00`). Ours builds
      each look from the race's own materials, so there's nothing to put back. What it turned up:
      `ReplaceCloakMaterials`' other branch, a name whose fifth letter isn't a digit, puts the
      hood in the robe's `CLK<nn>06` (`render/character_model.cpp`'s `material_for`).
    - **[UNCHECKED]** **`EQPlayer::SetToRandomRace`** (@005200da, from `CreatePlayerActor`): a
      race 20 spawn in zone 163 (Grieg's End) is given one of 46 races at random as it arrives or
      an illusion makes it race 20 (`core/zone_session.cpp`'s `SetToRandomRace`, `std::rand` for
      `RandNbr`).
      - **Not checked:** live, with a race 20 spawn in Grieg's End.
    - **[UNCHECKED]** **`CDisplay::SetUserRender`** (@004afb6e, from `InitDDraw` and
      `StartWorldDisplay`, always 0): `t3dSetRenderContextUserDefinedRenderMethod`'s table of the
      0x2a user-defined render methods, decoded as `renderPrimitive` reads the bits
      (`render::DescribeRenderMethod`).
      - **Done:** what draws as eqgfx's TnL path (`renderMeshElement` @1006c7f0, eqclient.ini's
        `UseTnL` default) does: a material with a bitmap textured whatever its method's bits 8..15
        (`powar`'s 0x53 tunnel walls, `poinnovation`'s POITMMCHN05), one without none (the 0x4b
        and 0x80000003 untextured ones), the non-user methods read as the same bits
        (`render::MaterialInfo`, `ZoneScene`, `CharacterModel`).
      - **Done:** full bright (lighting 4) on characters and items too (`CharacterModel::Batch::
        full_bright`: the cigar's tip, gequip2's additive glows), as on the zone. Ours: the TnL
        path lights every material by its vertices (README's Custom changes).
      - **Not checked:** `powar`'s tunnels and a cigar's tip on Windows.
      - **Notes:** gequip's PIPE-MOUTH (0x80000031) names a method past the table's end, which
        eqgfx reads from past the table; ours draws it as a lit textured one.
    - **[UNCHECKED]** **Two-sided materials** (`s3dSetMaterialDefTwoSided`, the 0x30 flags' bit 1).
      - **Done:** `WldMaterial::two_sided` alone decides, blended, masked or not, on characters,
        items and the zone, as eqgfx's back face culling (`processDynamicMeshBackfaceCulling`,
        `processMeshBackfaceCulling`) goes by +0x20 alone: the water and railings modelled as two
        faces back to back no longer blend twice or fight for depth (Qeynos' and Kaladim's water,
        Faydark's `BRAILING1`).
      - **Not checked:** on Windows (the D3D11 cull state), water from above and below.
    - **[OUT]** **`CDisplay::SetCameraFogMode`** (@004aca90) is `s3dSetCameraActorYon`: 200 in
      `sharvahl`, 300 in `shadowhaven`, 600 elsewhere, 250 at character select. Only eqgfx's
      region-list path in `t3dRenderPartialScene` reads it (the regions whose bounding sphere is
      past it don't draw their actors); with `UseUmbra` on (eqclient.ini's default, and ours,
      GameLogic.md's Occlusion culling) the dPVS path draws them whatever it is.
    - **[OUT]** **`CDisplay::renderDoll`** is the old UI's (46).
47. **[UNCHECKED]** **Spawn visibility** (`CDisplay::UpdatePlayerVisibility` @004af894, each frame
    from `RealRender_World`).
    - **Done:** a spawn of body type 0x40 or under invisible to us (`CDisplay_IsInvisible`,
      `FrontEnd::InvisibleToMe`) isn't drawn, nor the horse it rides (its `Mount` takes the rider's
      visibility), nor we and our horse while we're invisible to ourselves
      (`ZoneView::SetHiddenSpawns`, `SetSelfHidden`). The untextured horses and those with an old
      model's rider stay unseen (38).
    - **Done:** a living player, or an NPC on the move, not heard from in 12 s is hidden, and its
      horse (`ActorInfo`+0x19c+0xc: `ZoneSpawn::updated_ms`, a rider's horse's too; not races 72, 73
      and 141, nor our own horse, `pinstCharSpawn`), in `FrontEnd`'s frame.
    - **Done:** `RealRender_World`'s 12 s for moving a spawn: `process_physics` and `MovePlayer`
      skipped for one not heard from in 12 s, but a non-player standing still and race 72
      (`SpawnActor::Step`; checked in `scene_preview`, a walking NPC stopping at 12 s).
    - **Not checked:** live (an invisible player and an invisible rider, with and without seeing
      invisible; a player gone quiet, as a linkdead one is between EQMacEmu's 9 s updates).
    - **Notes:** `ProcessUpdateStats`' vehicle marker ('B' at +2 and +4, `0x12345678` at +11:
      `IsMovingTimer` 1, never hidden) isn't read: EQMacEmu never sends it.

48. **[DONE]** **Reported by players**, each checked against eqgame.
    - **[DONE]** **Rallos Zek's sword has no flame** (Plane of Tactics).
      - **Done:** particle clouds on a model's own bones (`render/character_model.cpp`), not only
        on what it holds; his blade burns in `scene_preview`.
      - **Done:** clouds in their bone's parent's space (flag 0x8000) grow with the actor, and what's
        made along a bone goes as far as its scale has it: his axe is wrapped in flame, as a TAKP
        screenshot has it (205 clouds have the flag, most in the Planes of Power).
    - **[DONE]** **Buff icons fade** with alpha.
      - **Done:** drawn unfaded whatever the window's alpha (`frontend/sidl.*`).
    - **[DONE]** **Emote NPCs' nameplates show** in Velious and Planes of Power zones.
      - **Done:** body types over 0x40 are hidden, name and all (`frontend/frontend.cpp`).
    - **[DONE]** **No sky** in the Plane of Justice, the Plane of Valor and the Wakening Land.
      - **Done:** `sky.s3d`'s TGA pictures are read (`DecodeTga`): the skies of 13 Planes of Power zones,
        Justice and Valor among them.
      - **Notes:** the Wakening Land's row in the server's `zone` table has sky 0, none: fine as it is.
    - **[DONE]** **The Seventh Hammer's skyline orb** stands still.
      - **Done:** meshes with vertex tracks move (`WldMesh::frames`).
    - **[DONE]** **The Plane of Water's fish** don't swim.
      - **Done:** their vertex tracks play (`ZoneScene::DrawAnimated`).
    - **[DONE]** **No trees** in the Wakening Land and the Plane of Growth.
      - **Done:** skeletal placed objects are drawn, animated (`ZoneScene::AddAnimated`). 36 zones
        had some missing: most of Kunark's and Velious's trees, Emerald Jungle's and Trakanon's
        plants, the Plane of Torment's chains.
      - **Notes:** zones load slower for it (Emerald Jungle 0.9 s to 1.7 s), and Emerald Jungle
        draws 42 ms a frame in the software renderer, from 7.
    - **[DONE]** **Quest NPCs drawn as humans** (a Norrath's Scion).
      - **Done:** hidden: its body type is 66 (with the nameplates above).
    - **[DONE]** **Firiona Vie's two ships** share one model.
      - **Done:** race 72 is `SHIP` for gender 0, else `PRE` (`render/actor_tags.cpp`).
    - **[DONE]** **Dragons stand in the ground** in Sleeper's Tomb, by Kerafyrm.
      - **Done:** `EQPlayer::SetHeights`' fixed scales and offsets (`render::SetHeights`).
    - **[DONE]** **A new halfling warrior starts in the ground.**
      - **Done:** an actor of ours made outside every region goes up to one, else to the zone's safe
        point, as `CreatePlayerActor` has it (`ZoneView::PlacePlayer`): Rivervale's, 0, 0. The
        client's own start (`InitPlayerStart`'s z 28), which world keeps, is between two floors.
      - **Notes:** only our own actor is moved, not other spawns: fine as it is.
    - **[DONE]** **Zoning into the Plane of Hate** puts us in the wall.
      - **Done:** we can walk out of the pillar the safe point, 0, 0, 0, is in, as in eqgame: its
        faces block only from outside (`ZoneScene::SweepSphere`). In a simulation all 16 ways out
        work, from none.
      - **Notes:** the Alter Plane: Hate and
        Plane of Tactics arrivals are clear of walls.
    - **[DONE]** **Some torches' flames** show their black background (The Overthere's braziers).
      - **Done:** a zone's material gives way to the equipment files' of the same name, as eqgfx
        keeps the first loaded (`render::EquipmentMaterials`): gequip's additive `FIRE1_MDF`.
    - **[DONE]** **Yelinak has no teeth** (Skyshrine).
      - **Done:** a skeleton's untextured materials are drawn in their pen color
        (`WldMaterial::pen`).
    - **[DONE]** **Skyshrine's NPCs idle too often.**
      - **Done:** a fidget starts only as a round of the idle ends (`SpawnActor::IdleCycled`).
    - **[DONE]** **Kael's giants are too loud.**
      - **Done:** their fidget loops play as seldom as their fidgets (above); how far they carry
        matches eqgame's.
    - **[DONE]** **Footsteps on ice** may be the wrong sound.
      - **Notes:** eqgame has no other step for ice: `CDisplay_PlayAnimationSound` (@004da6a2)
        doesn't ask what's underfoot, nor do ours.
    - **[DONE]** **Doors in Luclin and Planes of Power zones** are hard to click.
      - **Done:** the reach is across the ground, whatever the door's height over us
        (`ZoneDoors::UseSwitch`). The zone's invisible and see-through polygons let a click by
        (`ZoneScene::ClickStopped`): 12 of the Plane of Justice's doors stood behind an invisible
        wall and never took one. A click counts however far the mouse moved, let go within 750 ms.
    - **[DONE]** **The Planes of Power's skies** move the wrong way and are too bright.
      - **Done:** each layer's own drift, and its colors by height and time of day (`render::Sky`).
    - **[DONE]** **The Dreadlands' Nexus Scion** (an Iksar) wears a red robe, not a white one.
      - **Done:** a robe's cloth is looked up in every file: the Iksar's own has only the red one.
    - **[DONE]** **Wall torches in Luclin and Planes of Power zones** have no flames.
      - **Done:** placed objects' particle clouds (`ZoneScene::DrawParticles`).
    - **[OUT]** **A chelaki is invisible** in Dragon Necropolis.
      - **Notes:** the server's: NPC 123065 is race 127, an invisible man, with body type 66. Fine as
        it is.
    - **[DONE]** **The Blood Fire sword's held graphic** seems wrong.
      - **Done:** textures of 32x32 or less have no mipmaps, as in eqgfx: the fine red and black
        lines on its handle (IT42) no longer blur away.
      - **Notes:** only the handle is red and black: IT42's blade is plain grey.
    - **[DONE]** **True North does nothing.**
      - **Done:** SPA 56 turns the caster north (`ZoneView::FaceNorth`).
    - **[OUT]** **Every amygdalan in the Plane of Fear faced the same way.**
      - **Notes:** the server's: 13 of its 32 spawn points, the crowd's, head 217 to 223. Fine as it
        is.
    - **[DONE]** **Invisible walls in the Plane of Sky** stop jumping and falling off.
      - **Done:** a triangle blocks only from its front (`ZoneScene::SweepSphere`, as
        `checkRayTriangleCollision` @10004760), and a floor is found however far down. Of 1376
        walks off the islands in a simulation, 905 fall, from 248.
    - **[DONE]** **Rocks in the Temple of Veeshan and Veeshan's Peak** are slightly out of
      place.
      - **Done:** a placed object's second rotation turns the other way (`PlacementRotation`), from
        eqgfx's code and as doors do.
    - **[DONE]** **The Temple of Veeshan's wall banners** don't wave.
      - **Done:** with the trees (`ZoneScene::AddAnimated`).
    - **[DONE]** **Manaetic Prototype IX's light beams** (Plane of Innovation) are solid.
      - **Done:** a character's masked texture is blended by its alpha (`Blend::MaskedSoft`).
    - **[DONE]** **The lighting flashes** as we break the water's surface.
      - **Done:** a torch or lantern goes out in the water and stays out
        (`ZoneSession::SetBodyInWater`); it was relit at each bob over the surface.
      - **Notes:** the fog changes at once at the surface, as eqgame's does.

## Infrastructure / tooling

16. **[DONE]** **Packet record and replay.**
    - **Done:** `[Debug] RecordPackets=1` (GUI) or `--record DIR` (console) records; `--replay FILE`
      plays back in the GUI, console and `frontend_preview`.
17. **[TODO]** **A Linux GUI host** (SDL2 with OpenGL or Vulkan), since the front end is already
    portable. The same goes for a macOS one.
    - **[TODO]** **Fonts off Windows** (`frontend/font_text.*`; Windows always has `arial.ttf` and
      `arialbd.ttf`, and GDI fills the rest in).
      - **To do:** ship Liberation Sans (Regular and Bold; SIL OFL, its license in the release's
        `LICENSES/`, metric-compatible with Arial) and use it when `FontTextRenderer::FindArial`
        finds no Arial, so text never falls back to boxes (many Linux installs have neither; macOS
        has Arial only in `/System/Library/Fonts/Supplemental`).
      - **To do:** GDI's synthetic bold when there's no bold file (`FT_GlyphSlot_Embolden` on the
        regular face; today bold draws as regular).
      - **To do:** a fallback face (DejaVu Sans or Noto Sans, shipped) for characters Arial lacks,
        as GDI's font linking does: today they draw as boxes.
18. **[UNCHECKED]** **Text rendering** off GDI (`frontend/font_text.*`, FreeType 2.14.2 vendored in
    `third_party/freetype`).
    - **Done:** on Windows and in `frontend_preview` (Arial, or Liberation Sans, found by
      `FontTextRenderer::FindArial`; boxes without either). GDI's layout kept: lfHeight through the
      VDMX table, v35 hinting, hdmx advances, eqgfx's 4-bit glyph cells cut to their advance.
    - **Not checked:** widths checked against GDI on Windows (`GetTextExtentPoint32W` and `tmHeight`
      for heights 12, 14 and 25, both weights).
    - **Left out:** ClearType (eqmain's DEFAULT_QUALITY strings are per-channel on a ClearType
      desktop; ours are greyscale). Only eqmain's screens would show it, eqgfx's in-game text is
      greyscale glyph cells either way, and Linux and macOS draw greyscale by default.
    - **Notes:** synthetic bold and font linking only matter off Windows: 17's Fonts off Windows.
19. **[DONE]** **Connection handling** (`FrontEnd::ShowLostConnection`; the sessions' `Error`
    reasons).
    - **Done:** `CEverQuest_DisplayScreen`'s "YOU HAVE BEEN DISCONNECTED." (12353) for 3 s on a lost
      zone or world connection past server select, "THE SERVER IS NOT RESPONDING." (12354) for 2 s
      when the waits for the zone's address (180 s, 120 s zoning) or the profile and our spawn (180
      s) run out, then the game ends, as eqgame's does (it has no reconnect).
    - **Left out:** `CEverQuest::ProcessGame`'s (@00543cb9) offline game ("Couldn't connect to
      network, creating solo player..."): a developer's mode the shipped client never enters, since
      eqgame.exe only ever writes 0 to its flags (44's Playing offline, README's Left out).
20. **[PARTLY]** **Speed and stability.**
    - **Done:** zones load on `ZoneView`'s thread behind the loading screen; InitWorld's global
      models are loaded once for the world and kept from zone to zone (`m_world_models`,
      `CharacterModels::AddZone` swapping only the zone's own: a zone reloaded in 1.1 s rather than
      1.9 s, `frontend_preview ... reload`); a crash writes a minidump (`frontend/win32_crash.*`);
      `parser_tests` (`tests/parser_tests.cpp`, ctest) covers the file and data parsers. Spawn
      models are built as each spawn arrives (`ZoneView::ResolveModel`, as `CreatePlayerActor` from
      `EQPlayer::EQPlayer` and `CEverQuest_CreateInitialActors`), so a zone's are made as it's
      entered rather than as you come into range, and the GPU copies of what's loaded are made on
      the first frame (`ZoneView::PrepareTextures`, `Renderer::Prepare`). A slow frame writes a
      `hitch:` line to `Gnomebrew.log` and the debug menu shows a Memory row (`core/load_stats.h`).
      The spell effects (with gequip's sprites, the weather's too) and `sky.s3d` are read once for
      the world (`m_world_effects`, `m_world_sky`, `ZoneView::SetWorldEffects`), every spell effect
      texture made as they load (`SpellEffects::MakeBlits`, `SpellParticles::LoadTextures`: 424
      textures, about 150 ms and 31 MB decoded) rather than as an effect first plays.
    - **[OUT]** **Memory.**
      - **Done:** textures that came as DXT are kept block compressed under Direct3D and ours go
        once the GPU has them (`core/block_compress.*`, `Texture::Release`), and the archives are
        read lazily.
      - **Left out:** dropping the model files' WLDs, held whole (about 107 MB for the global files
        with every Luclin model on; `WldFile` reads meshes and tracks from them as models are built).
        A Luclin race's file is about 4 MB, 90% of it animation keyframes (0x12) already packed as
        integers; eqgame holds the same, unpacked into eqgfx's own structures, and the exe is 64-bit.
        Unpacking them all costs more memory (about twice, as floats), and reading a file again or a
        Luclin race's only when it first appears is a hitch as a new look comes into view.
      - **Left out:** the zone's geometry is held too: collision and the software `Rasterizer` need
        it every frame, and it goes with the zone.
      - **Left out:** each global file's textures made as it loads, as eqgfx does
        (`t3dLoadWorldFile` -> `t3dDefineBMInfo`): every texture of the global archives (most of
        their 150 MB) and its GPU copy held at once, and a longer load, against a texture decoded as
        its model is first built. Worth another look only if `Gnomebrew.log`'s `hitch:` lines show
        texture decodes, and then by decoding them on the loading thread.
      - **Left out:** sharing a model's geometry between looks isn't worth it (South Qeynos's 101
        looks hold 4.7 MB).
    - **To do:** tests of the WLD fragments (skeletons, animations, regions, lights) on made-up
      data, and of DDS and the spell file's columns; today those run only against a real install
      (`MYCLIENT_EQDIR`), and only `ReadMesh` of them.
    - **Not checked:** the crash handler checked on Windows (no crash has been made to happen yet).
    - **Not checked:** the spell effects and sky kept across a zone line, live and on Windows
      (checked on one zone in `scene_preview`: Luclin and old effects and the snow drawn).
44. **[OUT]** **What stays out**, so the decompile's function list (8128 in eqgame.exe, 5431 past
    the unwind stubs) isn't combed for it again. Ask before taking any of it up:
    - **[OUT]** **The old UI** (46).
    - **[OUT]** **Playing offline** (`GameState` 1, `DAT_00798560` or `DAT_00798620`):
      `ProcessGame`'s offline game (19), `SpellFizzled`,
      `CastingRequirementsMet` with `HasEnoughItemsForSpell` and `ExpendItemCharge`,
      `EQSwitch::SwitchWasOpened`, and what the server works out for itself at creation and on a
      level (`EQ_Character::InitMyLanguages` @004ba03a, `InitializeCharacterSkills` @004bce1d,
      `setSkillsByLevel` @004effec).
    - **[OUT]** **Sony's services:** the chat server until a server has one (35), the message board
      (`EQBBoard` @0049c140), housing (`EQ_Main::ClearHouseBank`, MSG_REQ_HOUSELOCK), /webupdate
      (left out, README's Custom changes), the client checks (`fillEvilProcessNames` @0055890c,
      `initializeClientValidationString` @005588b7, the exe checksum of 25), account screens (43).
    - **[OUT]** **Voice recognition** (left out, README's Custom changes), the IME (`CIMEManager`,
      `CEditWnd`'s composition handlers) and the other locales' text (the Korean, French and German
      grammar rules, `ConvertNameToLocal`).
    - **[OUT]** **Windows and Miles plumbing** we replace rather than port: `EverQuest_wndproc`,
      DirectInput (`initializeDirectInputKeyboard`, `GetMouseInputData`), `rdp_*` and
      `NetworkConnection` (`third_party/rdplib`), `SoundManager`'s Miles calls, `CXStr`, the XML and
      SIDL loaders' internals (`XMLDocument`, `CParseTokenXML`, `UIElement` and the generated
      `*Control` and `UI*` classes), the C runtime.

45. **[UNCHECKED]** **Single player** (`singleplayer/`, the start screen's SINGLE PLAYER,
    `frontend/setup_panel.*`, `frontend/notice_panel.*`, `FrontEnd::AskSinglePlayerCharacter`).
    - **Done:** its question lists the Gnomebrew-SinglePlayer-Server releases (GitHub's API, plus
      what's downloaded), keeps the player's release (`[SinglePlayer] Release`) picked until they
      pick another, and spells out every download, file and folder change with sizes (each release's
      `bundle-info.ini`). The launcher downloads the picked release, checks its SHA-256, unpacks it,
      makes the MariaDB database and imports the world, applies the bundle's `sql/migrations`,
      writes the servers' config and starts MariaDB, the login server, world and `eqlaunch
      singleplayer` on 127.0.0.1; the front end logs in by itself and picks the world. Checked on
      Linux end to end (`sp_check`, `frontend_preview --singleplayer`, fake releases from the native
      server build). A download that stopped goes on from its `.part` (an HTTP range). A `db/` an older
      MariaDB made gets `mariadb-upgrade` (`db/gnomebrew-mariadb`: the version it's at). `[SinglePlayer]
      GM` (OPTIONS' Gnomebrew page, Single Player group, off) makes every local account a GM;
      `KeepItemsOnDeath` (on) sets the rule `Character:DeathItemLossLevel` to 255 as the server starts
      (`Launcher::SetDeathItemLoss`), so items and coin stay on the player and the corpse is naked. The plan's database and
      `runtime/` sizes are the release's `[installed]`, or about 400 and 20 MB without it. Quitting from
      the zone without camping saves: the server's `eqlaunch` waits for its zones to stop, which is
      when they save (it killed them at once on Windows).
    - **Done:** every server release from v0.2 has `eqlaunch`'s wait, `mariadb-upgrade` and
      `[installed]`. GitHub lists v0.4 to v0.7 (v0.1 to v0.3 are gone), each with its zip and
      `bundle-info.ini`, built by the server repo's MSVC build and bundle (`windows/build.ps1`,
      `singleplayer/package.ps1`, `measure-install.ps1`).
    - **Done:** checked on Windows, in regular use there since v0.4: releases picked from
      SINGLE PLAYER's list (GitHub's API through WinHTTP), downloaded, set up (`mariadb-install-db.exe`
      and its `my.ini`) and played (the 3-zone limit was found that way, now 30). Also seen working
      there: a resumed download (WinHTTP's range), quitting from a zone without camping and finding it
      saved (Ctrl+C through `AttachConsole`, `eqlaunch`'s wait), the servers stopping as Gnomebrew
      closes (the job object), and the folder picker with the restart on a new TAKP folder.
    - **Done:** once the server's up, who to play: every character on it (`Launcher::RefreshCharacters`
      reads the login server's accounts, the world's rows and their characters), the account picked
      last (`[SinglePlayer] Account`) picked already, and New character on the first of
      `singleplayer`, `singleplayer2`... with none. Each character has an account of its own, so any
      of the others can be a bot (`BotHooks::set_characters` makes them the roster, each with its
      account); one the bots are playing camps out first. Character select has one slot, that
      character or Create a New Character (`FrontEnd::SinglePlayerSlot`). Checked on Linux:
      `frontend_preview --singleplayer` with `$GB_SP_PICK` (a character, `new`) and `$GB_SP_ADD`
      (`/bot add` of another character on its own account, which joined the group).
    - **Not checked:** the characters' question and the one-slot character select on Windows, and a
      `/bot switch` between two characters on `singleplayerN` accounts.
    - **Not checked:** `KeepItemsOnDeath` live: a death past level 10 with it on (up at the bind
      point with everything, a naked corpse to resurrect) and with it off (back to 10).
    - **Not checked:** `mariadb-upgrade.exe` on an older `db/`: every release so far ships MariaDB
      11.8.10, so it has never run. The first release with a newer MariaDB will be the test.
    - **Left out:** UCS isn't started: single player has no chat channels.
    - **Left out:** QueryServ isn't started: it only logs, its rules are off by default, and world keeps
      the player event logs itself.

48. **[PARTLY]** **Headless client bots** (`bots/`, `gnomebrew-bots`; the design and its phases are in
    `HeadlessClientBots.md`; its "Where it was left" has what's next, in order).
    - **Done:** phase 1a, one cleric: its login, world and zone connections with retries, the trail
      it follows, zone lines (from the leader's own session, or `/who` for a leader playing
      elsewhere), assisting, choosing, casting and stopping heals, scribing and memorizing them,
      resting, eating, the group invitation, and death. Checked on Linux against the local server.
    - **Done:** phase 1b, the early load check at 6, 12 and 24 bots (`bots/load_meter.*`; numbers in
      `HeadlessClientBots.md`).
    - **Done:** phase 1c's code, the switch (`frontend/character_switch.cpp`, `frontend/character_state.h`,
      `bots/bot_runner.*`): `/bot add`, `switch`, `camp` and `/bot` after SINGLE PLAYER's login.
    - **Done:** `/bot add NAME CLASS [RACE]`, a new bot coming to the player and `/bot come NAME` for the others, from any
      zone (the server's `#botcome`). Others stay in the zone they're in.
    - **Done:** a switch in a raid (`frontend/raid_state.*`), and bots taking a raid invitation.
    - **Done:** spells in the book by themselves, at login and at each level, for bots and the player's own characters
      (the server's `autoscribe.lua`).
    - **Done:** `/bot sync [NAME]`, up to the player's level with its keys and zone flags (the server's `#botsync`).
    - **Done:** skills at the most for the level by themselves, from level 1, for bots and the player's own characters (the server's
      `autoskill.lua`).
    - **Done:** the shared brain (`bots/brain.*`, `bots/spell_use.*`): one picture of each zone's party and enemies, and a job for each
      bot: tanking and taunts, shared healing, mez, root, slow, nukes. Gems by class. `/bot log` shows what was decided and why.
    - **Done:** the bots' window (`/bot`, `frontend/bots_window.*`): every `/bot` command, the live log, and a background
      that goes see-through by itself. Groups saved by name and recalled into the player's group (`frontend/bot_groups.*`).
      `/bot stay`, `follow`, `active`, `permissive` and `passive`: orders the brain goes by (`BotOrders`).
      `/bot delete`, confirmed, takes the character off the server (`BotConnection::Delete`).
    - **Done:** walking by the physics clients draw them with, at the leader's pace, along their trail (`bots/walk.*`).
    - **Done:** routes round the walls (`bots/zone_walls.*`, `bots/zone_routes.*`), from the server's Maps: `.map`, `.path` and `.nav`
      (Detour), and a search over the floor where those have gaps. For what's off the leader's trail: enemies, heals, where a bot
      stays, catching up. Checked live in Lower Guk, Blackburrow, Qeynos and Erudin.
    - **Done:** `/bot come` summons a bot however near it is, so one that's stuck needs no rule of its own.
    - **Done:** casters walk to where they see an enemy before a spell that harms (`Mob::CastSpell`'s check), if that's near.
    - **Done:** melee bots hit from behind (`bots/flank.*`), where an enemy can't dodge, parry, block or riposte: all but the tank and
      whoever it's on.
    - **To do:** melee has no limit on how far round it runs to an enemy, on another floor say; casters have one (150 units).
    - **To do:** bots' speed in water. The leader's trail runs straight through walls after a teleport of under 250 units
      (`Trail::Jump`).
    - **To do:** the rest of phase 2: camp and crawl, mana breaks, recovering from a wipe.
    - **Done:** a new bot's gender and face (0..7) are random (`ParseNewBot`, `MakeCharacter`).
    - **To do:** a new bot's hair, beard and eye colors at random (character creation's
      `SetDefaultFacialFeaturesByFace(-1, 1, 1)`, `frontend/face_pick.cpp`): they stay 0, the model's
      defaults. Its deity and home city are the first its race and class allow.
    - **Done:** buffs out of a fight (`bots/buffing.*`, `Brain::Buff`): health, armor, mana, haste, stats, damage shield, run speed, by what
      stacks, for the group at once when it pays; `/bot buff [NAME]` tops them up.
    - **Done:** buffs: resists against what enemies in the zone cast, runes, and in a fight runes, Avatar's like and heals over time
      (`Brain::BuffInFight`). Which each bot casts: `/bot buffs NAME KIND always|never|auto` and the window's Buffs page, kept in
      `[SinglePlayer] BotBuffs`.
    - **Done:** damage over time (`SpellUse::Dot`): necromancers, shamans and druids, on what lives long enough, by what stacks.
    - **To do:** damage over time for shadow knights, rangers, beastlords, magicians and enchanters.
    - **Done:** cures (`bots/curing.*`, `Brain::Cure`): poison, disease, curses and blindness, only with a spell the zone's rule lets work.
    - **Done:** resurrection (`Brain::Raise`), after a fight or by `/bot rez`; a bot that says yes to one goes back to its corpse (`Bot::Raised`).
    - **Done:** a resurrected bot loots its corpse and puts its gear on again (`Bot::Recover`, `Bot::Dress`): what it wore as it died,
      the corpse nearest where it was raised, each item with auto loot (what it wore first), then a swap into each worn slot it had and
      what it didn't wear back in the bags. Checked live in South Qeynos: Ear2, Wrist2, both hands and a ring back where they were,
      a spare ring out of the worn slot the zone put it in, a backpack with what was in it.
    - **Not checked:** a corpse with more than 30 items, a lore item it already has, full bags, and a bot raised again before it's done.
    - **To do:** a bot that dies with nothing on (its gear still on an earlier corpse) has only the corpse it's raised from looted.
    - **Not checked:** damage over time from a druid, a shaman or two casters at once; cures of disease, curses and blindness; a paladin's or
      a necromancer's resurrection, and one after a real wipe; Avatar in a fight; the Buffs page on Windows.
    - **Done:** pets (`BuffKind::Pet`, `Bot::LeadPet`): necromancers, shadow knights, magicians, shamans, druids and beastlords summon their
      best when they carry its reagents, and send it at whom the party fights.
    - **Done:** a bot takes a trade from the player and accepts it by itself, if it has the room.
    - **To do:** pets: enchanters' animations, short-lived ones, healing and buffing them.
    - **To do:** a bot gives nothing in a trade: only by switching to it.
    - **Not checked:** pets other than a necromancer's first, one told to taunt or called off a living enemy, and the player's own pet
      bringing the bots into a fight. A trade of a bag, of coins, or of several items.
    - **Not checked:** buffs in a raid (with the game's own player as the leader they're checked).
    - **To do:** the brain's missing jobs: a shadow knight's spells, resist debuffs, snares, off-tanks, Lay on Hands, Harm Touch,
      Feign Death, disciplines, bows and throwing. Choosing who tanks: the player does only as a warrior, paladin or shadow knight.
    - **Done:** combat abilities (`frontend/strikes.*`): of those on the one timer (kick, bash, slam, backstab, the monk's), the one worth
      most for its time. A monk's Mend. The player's own character does the same while auto attack's on, Mend aside, with Taunt as a tank
      (`frontend/auto_abilities.cpp`, `[SinglePlayer] AutoAbilities`).
    - **Done:** a bot added with `/bot add` is invited into the player's group once it's in their zone, if there's room
      (`BotGather::Added`).
    - **Done:** the bots' window, Bots page: Show offline, and sorted by a click on a column's heading (the other way round by a second);
      both kept with the character's layout.
    - **Done:** walking bots stay on top of the ground where it bulges between them and where they're going (`Bot::KeepAboveGround`).
    - **To do:** phase 3's hiring that syncs by itself, a bench, and orders other than the buffs kept from one game to the next.
    - **To do:** the later phases.
    - **To do:** the other zone's weather after a switch into it (the bot has had its `OP_Weather`).
    - **To do:** the chat server (UCS) stays logged in as the character first entered with.
    - **To do:** a chat window the other character's layout doesn't have loses its text in a switch.
    - **Not checked:** routes on Windows, and to a zone line off the trail. Casters' sight in a pull, for a mez, and on a mesh. Hitting from behind with several
      in melee, or with a bot as the tank.
      A bash with the 2 Hand Bash alternate ability, a slam, Mend, a necromancer bot's lifetaps, and an added bot's invitation in the game.
    - **Not checked:** the brain in a full group with the player as tank or healer, in a dungeon; a switch in a raid in a fight or with more than two in it, the bots' window on Windows, a recall by a raid's group leader, the launcher turning the server's bot
      commands on, and a switch with a pet or
      on a horse.
    - **Left out:** a switch on a boat.
    - **Not checked:** being charmed or stunned, giving up on an unanswered camp, and `gnomebrew-bots.exe` on
      Windows.
49. **[UNCHECKED]** **The quest journal** (ours, SINGLE PLAYER only: README's Single player only).
    - **Done:** the quests worked out from the server's scripts and dump (`tools/generate-quest-index.py`, with
      `tools/lua_quests.py`, a small Lua interpreter) into `frontend/quest_data.cpp`; its report checks that each item
      number a script hands in or gives was found.
    - **Done:** QUEST ITEM and Quest reward in the item display, and the journal (`frontend/quest_journal.*`, `/journal`):
      items, NPCs, zones, all the steps to a reward, what's carried, a search, Back, Hide spoilers, and See the item (the
      zone's answer to `OP_ItemLinkResponse`, checked against the local server with `eqclient --click-link`).
    - **Done:** ingredients an NPC names for what's made with its kit or pattern, and what's made of them.
    - **To do:** the talk of NPCs that take and give nothing, where it's about a quest.
    - **Not checked:** in a real SINGLE PLAYER game, and on Windows.
    - **Notes:** `potimea/219053.lua` calls too deep to be followed to its end. 25 items handed in have no source in the
      data, some of them summoned by a spell, which the generator doesn't look at.

## Old UI

46. **[OUT]** **The old UI** (`DAT_008092d8` 0; eqgame's UI before the SIDL windows). Gnomebrew has
    only the new UI, so all of this stays out; it's gathered here so the decompile isn't combed for
    it again. Ask before taking any of it up.
    - **[OUT]** **The classes:** `EQ_Main` and its 17 subclasses (`draw`, `ProcessButton`,
      `doHotButton`, `DoMerchant`, `DoLoot`...), `EQ_Bag`, `EQ_Book`, `EQ_CharCreateS`,
      `EQ_CharSelS`, `EQ_CreateBS`, `EQ_DragItem`, `EQ_Guide`, `EQ_ItemData`, `EQ_3DView`'s drawing,
      `EQ_TextIO`, `EQ_Overlay`, `EQ_HSlider`, `EQ_Requestor`, and `EQ_Columns` (the old UI's gems
      game).
    - **[OUT]** **`CDisplay::renderDoll`** (@0049f61b, from `RealRender_World`): the inventory's 3D
      model.
    - **[OUT]** **The hit windows** (`DrawHits` @00501483). /hitsmode and /clearhits are done as the
      new UI has them (24).
    - **[OUT]** **Keymap commands** (6) that return at once in the new UI: 81..84, the chat line's
      cursor (`EQ_TextIO`'s; the new UI's edit box has its own keys, done), 62 Backdrop, 89 Lock
      windows (`[Defaults] LockWindows`, eqstr 12376 and 12363) and 96 Toggle chat window
      (`HideChatWin`).
    - **[OUT]** **Commands** (35):
      - **[OUT]** /newui (@004ffa57, `[Defaults] NewUI`: eqstr 15012 and 15013, the old UI the next
        run).
      - **[OUT]** /edit (@004fa6fc): a GM's, old UI only (`IsGameMaster` and `DAT_008092d8` 0).
        `EQ_Guide::Edit` (@0044fb96), with the guide window up (+0x10) in its state 4 (+0x8c),
        copies the line (up to 255 characters) into its current entry, or says eqstr 0x4293 for
        none.
      - **[OUT]** /invwinlabels (@004fdc50, `InvWinLabels`, `DAT_007cf20c`): on, off or flipped,
        "Inventory Window Labels *ON*" or "*OFF*"; the labels are the old inventory's.
      - **[OUT]** /wincolor (@004fddcd): the old windows' color (`WriteWindowColor` @004fdcfb).
    - **[OUT]** **Packets** and the rest of eqgame's `DAT_008092d8 == 0` branches:
      `msg_snd_trader_eq` (0x4217, 33), /note's `notes.txt` line (29).

## Order

1. **[DONE]** Packet replay (16), so the rest can be built offline.
2. **[DONE]** The window manager (1).
3. **[DONE]** The Player, Target and Chat windows (2, 3), which prove out the whole SIDL pipeline.
4. **[DONE]** Nameplates and the target indicator (9, 10).
5. **[DONE]** What the zone already sends and we drop, since it leaves our state wrong:
   `OP_DeleteCharge` and `OP_Reward` (37), then disarm's answer (24). The poison's answer (2).
6. **[DONE]** Camping's checks, countdown and calling off (40). The MOTD as we enter (3).
7. **[DONE]** Keys and lockpicks on doors (41), then ladders (22).
8. **[DONE]** Inspecting and the player notes window (29), the tracking window (24), breath and
   drowning (34).
9. **[DONE]** The stale Keyboard page rows (5), and the do-nothing commands that say "not supported"
   (35).
10. **[DONE]** The spell effects' textures made as they load and kept from zone to zone with the sky
    (20), spawns gone quiet for 12 s hidden and left where they are (47), and corpses named as
    `IDied` names them (31).
