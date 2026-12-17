#include "window_children.h"

#include "sidl.h"

#include <cstdlib>
#include <sstream>

namespace
{
	struct Children
	{
		const char *screen;
		const char *names; // "Buff#0-14": Buff0 to Buff14
	};
	// The ones CDisplay::InitGameUI makes, and the chat's. Not a bag's, made when one's opened, nor
	// PetitionQWindow and SoulmarkWnd, a GM's, which TAKP's XML doesn't have.
	const Children Windows[] = {
		{"AAWindow",
			"LessExpButton MoreExpButton Timer TrainButton HotButton DoneButton Subwindows List#1-5 Page#1-5 "
			"Description"},
		{"ActionsWindow",
			"ACTW_ActionsSubwindows ActionsMainPage AMP_WhoButton AMP_InviteButton AMP_FollowButton "
			"AMP_DisbandButton AMP_CampButton AMP_SitButton AMP_StandButton AMP_RunButton AMP_WalkButton "
			"ActionsAbilitiesPage AAP_FirstAbilityButton AAP_SecondAbilityButton AAP_ThirdAbilityButton "
			"AAP_FourthAbilityButton AAP_FifthAbilityButton AAP_SixthAbilityButton ActionsCombatPage "
			"ACP_MeleeAttackButton ACP_RangeAttackButton ACP_FirstAbilityButton ACP_SecondAbilityButton "
			"ACP_ThirdAbilityButton ACP_FourthAbilityButton ActionsSocialsPage ASP_SocialPageRightButton "
			"ASP_SocialPageLeftButton ASP_CurrentSocialPageLabel ASP_SocialButton#1-12"},
		{"AlarmWnd",
			"ALRW_OkButton ALRW_CancelButton ALRW_NeverShowAgainCheckbox ALRW_HoursEditbox "
			"ALRW_MinutesEditbox"},
		{"BankWnd",
			"DoneButton BW_Money#0-3 BW_BankerName BW_BankSlot#0-7"},
		{"BazaarSearchWnd",
			"BZR_ItemList BZR_QueryButton BZR_WelcomeButton BZR_UpdatePlayerButton BZR_RequestItemButton "
			"BZR_Default BZR_ItemNameLabel BZR_PlayersLabel BZR_ItemSlotLabel BZR_StatSlotLabel "
			"BZR_RaceSlotLabel BZR_ClassSlotLabel BZR_ItemTypeLabel BZR_SearchResultLabel BZR_MaxPriceLabel "
			"BZR_MinPriceLabel BZR_ItemSlotCombobox BZR_StatSlotCombobox BZR_RaceSlotCombobox "
			"BZR_ClassSlotCombobox BZR_ItemTypeCombobox BZR_PlayersCombobox BZR_ItemNameInput "
			"BZR_MaxPriceInput BZR_MinPriceInput"},
		{"BazaarWnd",
			"BZR_BazaarSlot#0-79 BZW_BazaarSlotsWnd BZW_SetPrice_Button BZW_Start_Button BZW_End_Button "
			"BZW_Clear_Button BZW_List_Button BZW_BazaarText BZW_Remove_Button BZW_Add_Button BZW_Money0 "
			"BZW_Money1 BZW_Money2 BZW_Money3"},
		{"BookWindow",
			"RightButton LeftButton DoneButton Page0 Page1"},
		{"BuffWindow",
			"Buff#0-14"},
		{"BugReportWindow",
			"Edit Prompt BugTypes DupButton CrashButton TargetButton FlagsButton TargetName CancelButton "
			"SendButton LocX LocY LocZ"},
		{"CastSpellWnd",
			"CSPW_Spell#0-7 CSPW_SpellBook"},
		{"ChatWindow",
			"CWChatInput CWChatOutput"},
		{"ColorPickerWnd",
			"CPW_TC#0-15Button CPW_RedSlider CPW_RedSliderInput CPW_GreenSlider CPW_GreenSliderInput "
			"CPW_BlueSlider CPW_BlueSliderInput CPW_Accept_Button"},
		{"ConfirmationDialogBox",
			"Yes_Button No_Button OK_Button TextOutput"},
		{"CursorAttachment",
			"CA_SpellGem"},
		{"FacePickWindow",
			"Face_Down_Button Face_Up_Button Hair_Down_Button Hair_Up_Button Hair_Color_Down_Button "
			"Hair_Color_Up_Button Eyes_Down_Button Eyes_Up_Button Beard_Down_Button Beard_Up_Button "
			"Beard_Color_Down_Button Beard_Color_Up_Button Wode_Down_Button Wode_Up_Button Random_Button "
			"Accept_Button Cancel_Button"},
		{"FeedbackWindow",
			"FBKW_UserName FBKW_FeedbackInput FBKW_CancelButton FBKW_SendButton"},
		{"FileSelectionWnd",
			"FileList Entry DirHistory UpButton OK Cancel"},
		{"FriendsWindow",
			"AddButton WhoButton DeleteButton ContactButton NameInput FriendsList IgnoreAddButton "
			"IgnoreDeleteButton IgnoreNameInput IgnoreList Subwindows"},
		{"GemsGameWnd",
			"GGW_StartButton GGW_DoneButton GGW_Instructions GGW_Instructions2 GGW_Instructions3 GGW_Paused "
			"GGW_LargeWave GGW_LargeWaveNbr GGW_Score GGW_ScoreNbr GGW_Wave GGW_WaveNbr GGW_GameOver "
			"GGW_HighScores GGW_ScoreHeader GGW_WaveHeader GGW_Next GGW_Special GGW_HighName#0-9 "
			"GGW_HighScore#0-9 GGW_HighWave#0-9 GGW_GameView GGW_SpellGem"},
		{"GiveWnd",
			"GVW_MyMoney#0-3 GVW_Give_Button GVW_Cancel_Button GVW_NPCName GVW_MyItemSlot#0-3"},
		{"GroupWindow",
			"InviteButton DisbandButton FollowButton DeclineButton PetGauge#1-5"},
		{"HelpWindow",
			"Display BackButton Contents"},
		{"HotButtonWnd",
			"HB_PageLeftButton HB_PageRightButton HB_CurrentPageLabel HB_Button#1-10 HB_InvSlot#1-10 "
			"HB_SpellGem#1-10"},
		{"InspectWnd",
			"INSW_Edit DoneButton"},
		{"InventoryWindow",
			"InvSlot#1-29 IW_Money#0-3 IW_Destroy IW_Skills IW_AltAdvBtn DoneButton AltAdvLabel AltAdvGauge "
			"IW_CharacterView"},
		{"ItemDisplayWindow",
			"ItemDescription IconButton"},
		{"LoadskinWnd",
			"LoadButton INIButton SkinList"},
		{"LootWnd",
			"LW_CorpseName DoneButton LootInvWnd LW_LootSlot#0-29"},
		{"MerchantWnd",
			"MW_MerchantName MW_SelectedItem MW_Buy_Button MW_Sell_Button DoneButton MerchantSlotsWnd "
			"MW_MerchantSlot#0-79"},
		{"MusicPlayerWnd",
			"PlayButton StopButton BackButton NextButton PauseButton RandomButton DeleteButton AddButton "
			"ClearButton SaveButton SongTimer SongSelector Volume"},
		{"NoteWindow",
			"Note DoneButton"},
		{"OptionsWindow",
			"OPTW_OptionsSubwindows OptionsGeneralPage OGP_FastItemDestroyCheckbox OGP_GuildInvitesCheckbox "
			"OGP_LootAutosplitCheckbox OGP_AnonymousCheckbox OGP_RoleplayingCheckbox OGP_LoadSkinButton "
			"OGP_PlayerTradeCombobox OGP_ItemDroppingCombobox OGP_SoundRealismSlider "
			"OGP_SoundRealismValueLabel OGP_MusicVolumeSlider OGP_MusicVolumeValueLabel OGP_SoundVolumeSlider "
			"OGP_SoundVolumeValueLabel OptionsDisplayPage ODP_PCNamesCheckbox ODP_NPCNamesCheckbox "
			"ODP_LevelOfDetailCheckbox ODP_GammaSlider ODP_GammaValueLabel ODP_ClipPlaneSlider "
			"ODP_ClipPlaneValueLabel ODP_VideoModesButton ODP_ParticleDensityCombobox ODP_SkyCombobox "
			"ODP_FadeDelaySlider ODP_FadeDelayValueLabel ODP_FadeDurationSlider ODP_FadeDurationValueLabel "
			"ODP_WindowAlphaSlider ODP_WindowAlphaValueLabel ODP_FadeToAlphaSlider ODP_FadeToAlphaValueLabel "
			"ODP_SpellParticlesDensityCombobox ODP_SpellParticlesNearClipCombobox "
			"ODP_SpellParticlesOpacitySlider ODP_SpellParticlesOpacityValueLabel OptionsMousePage "
			"OMP_InvertYAxisCheckbox OMP_LookSpringCheckbox OMP_MouseLookCheckbox OMP_MouseSensitivitySlider "
			"OMP_MouseSensitivityValueLabel OptionsKeyboardPage OKP_KeyboardFilterCombobox "
			"OKP_KeyboardAssignmentList OKP_DefaultKeysButton OptionsChatPage Chat#0-9 DamageShields "
			"NPCSpells PCSpellsComboBox BardSongsComboBox CriticalSpellsComboBox CriticalMeleeComboBox "
			"OptionsColorPage UserColor#0-71 UserColorDefault"},
		{"PetInfoWindow",
			"GuardButton AttackButton BackButton SitButton LostButton FollowButton TauntButton"},
		{"PlayerNotesWindow",
			"PlayerNotesInput"},
		{"PlayerWindow",
			"PetHP"},
		{"QuantityWnd",
			"QTYW_Slider QTYW_SliderInput QTYW_Accept_Button"},
		{"RaidOptionsWindow",
			"RAIDOPTIONS_LooterList RAIDOPTIONS_LooterListLabel RAIDOPTIONS_CurrentLootTypeLabel "
			"RAIDOPTIONS_CurrentLootType RAIDOPTIONS_SetLootTypeLabel RAIDOPTIONS_SetLootTypeCombo "
			"RAIDOPTIONS_ClassColorLabel RAIDOPTIONS_ClassColor#0-14"},
		{"RaidWindow",
			"RAID_PlayerList RAID_PlayerListLabel RAID_NotInGroupPlayerList RAID_NotInGroupPlayerListLabel "
			"RAID_PlayerCountLabel RAID_LevelAverageLabel Raid_InviteButton Raid_DisbandButton "
			"Raid_AcceptButton Raid_DeclineButton Raid_MakeLeaderButton Raid_OptionsButton "
			"Raid_AddLooterButton Raid_RemoveLooterButton"},
		{"SelectorWindow",
			"SELW_CastSpellToggleButton SELW_ActionsToggleButton SELW_InventoryToggleButton "
			"SELW_PetInfoToggleButton SELW_FriendsToggleButton SELW_OptionsToggleButton "
			"SELW_HotboxToggleButton SELW_BuffToggleButton SELW_HelpToggleButton"},
		{"SkillsSelectWindow",
			"SKSW_SkillSelectorList"},
		{"SkillsWindow",
			"SkillList DoneButton"},
		{"SocialEditWnd",
			"SEW_Accept_Button SEW_Clear_Button SEW_NameInput SEW_Line#0-4Input SEW_TC#0-19Button"},
		{"SpellBookWnd",
			"SBW_Spell#0-15 SBW_PageDown_Button SBW_PageUp_Button SBW_MemPage0_Button SBW_MemPage1_Button "
			"DoneButton"},
		{"TextEntryWnd",
			"Entry Prompt OK Cancel"},
		{"TrackingWnd",
			"TRW_TrackingList TRW_TrackPlayersCombobox TRW_TrackSortCombobox TRW_TrackButton "
			"TRW_FilterRedButton TRW_FilterYellowButton TRW_FilterWhiteButton TRW_FilterBlueButton "
			"TRW_FilterLightBlueButton TRW_FilterGreenButton DoneButton"},
		{"TradeWnd",
			"TRDW_HisMoney#0-3 TRDW_MyMoney#0-3 TRDW_Trade_Button TRDW_Cancel_Button TRDW_HisName TRDW_MyName "
			"TRDW_TradeSlot#0-15"},
		{"TrainWindow",
			"TrainButton DoneButton SkillList CoinCount#0-3 ExpLabel PracticeLabel PracticeCount MoneyLabel"},
		{"VideoModesWindow",
			"VIDW_VideoResolutionsList VIDW_RefreshRateCombobox VIDW_BitDepthCombobox VIDW_AcceptButton"},
	};
}

std::vector<std::string> MissingWindowChildren(const SidlDefinitions &defs)
{
	std::vector<std::string> missing;
	for (const Children &window : Windows) {
		SidlWindow wnd;
		std::string error;
		if (!wnd.Build(defs, window.screen, error))
			continue;
		auto check = [&](const std::string &name) {
			if (!wnd.Find(name))
				missing.push_back("Could not find child " + name + " in " + window.screen);
		};
		std::istringstream names(window.names);
		for (std::string name; names >> name;) {
			size_t hash = name.find('#');
			if (hash == std::string::npos) {
				check(name);
				continue;
			}
			char *end = nullptr;
			long first = std::strtol(name.c_str() + hash + 1, &end, 10);
			long last = std::strtol(end + 1, &end, 10);
			for (long i = first; i <= last; ++i)
				check(name.substr(0, hash) + std::to_string(i) + end);
		}
	}
	return missing;
}
