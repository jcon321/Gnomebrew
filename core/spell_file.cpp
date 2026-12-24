#include "spell_file.h"

#include <cstdlib>
#include <fstream>
#include <vector>

namespace
{
	constexpr size_t NameField = 1, TeleportZoneField = 3, YouCastField = 4, OtherCastsField = 5, CastOnYouField = 6, CastOnOtherField = 7,
	                 FadesField = 8, RangeField = 9, AoeRangeField = 10, CastTimeField = 13, RecoveryField = 14, RecastField = 15, DurationFormulaField = 16, DurationField = 17,
	                 AeDurationField = 18, ManaField = 19, FirstBaseField = 20, FirstMaxField = 32, FirstFormulaField = 58,
	                 GoodEffectField = 71, ActivatedField = 72, ResistTypeField = 73, FirstSpaField = 74, TargetTypeField = 86, SkillField = 88, ZoneTypeField = 89, FirstComponentField = 46, FirstCountField = 50, FirstFocusItemField = 54, FirstClassField = 92,
	                 CastingAnimField = 107, TargetAnimField = 108, TravelTypeField = 109, EffectField = 110, IconField = 131,
	                 NewEffectField = 132, DeletableField = 136, RecourseField = 137;
}

bool SpellFile::Load(const std::string &path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return false;
	m_spells.clear();
	std::string line;
	std::vector<std::string> fields;
	while (std::getline(file, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		fields.clear();
		size_t start = 0;
		while (true) {
			size_t end = line.find('^', start);
			fields.push_back(line.substr(start, end == std::string::npos ? std::string::npos : end - start));
			if (end == std::string::npos)
				break;
			start = end + 1;
		}
		if (fields.size() <= DeletableField || fields[0].empty())
			continue;
		auto number = [&](size_t field) { return std::atoi(fields[field].c_str()); };
		SpellInfo spell;
		spell.name = fields[NameField];
		spell.teleport_zone = fields[TeleportZoneField];
		spell.you_cast = fields[YouCastField];
		spell.other_casts = fields[OtherCastsField];
		spell.cast_on_you = fields[CastOnYouField];
		spell.cast_on_other = fields[CastOnOtherField];
		spell.fades = fields[FadesField];
		spell.range = static_cast<float>(std::atof(fields[RangeField].c_str()));
		spell.aoe_range = static_cast<float>(std::atof(fields[AoeRangeField].c_str()));
		spell.cast_ms = number(CastTimeField);
		spell.recovery_ms = number(RecoveryField);
		spell.recast_ms = number(RecastField);
		spell.ae_duration = number(AeDurationField);
		spell.mana = number(ManaField);
		spell.duration_formula = number(DurationFormulaField);
		spell.duration = number(DurationField);
		for (int i = 0; i < 12; ++i) {
			spell.base[i] = static_cast<int16_t>(number(FirstBaseField + i));
			spell.max[i] = static_cast<int16_t>(number(FirstMaxField + i));
			spell.formula[i] = static_cast<uint8_t>(number(FirstFormulaField + i));
		}
		spell.good_effect = static_cast<uint8_t>(number(GoodEffectField));
		spell.activated = static_cast<uint8_t>(number(ActivatedField));
		spell.resist_type = static_cast<uint8_t>(number(ResistTypeField));
		for (int i = 0; i < 12; ++i)
			spell.spas[i] = static_cast<uint8_t>(number(FirstSpaField + i));
		spell.first_spa = spell.spas[0];
		spell.target_type = static_cast<uint8_t>(number(TargetTypeField));
		spell.skill = number(SkillField);
		spell.zone_type = static_cast<uint8_t>(number(ZoneTypeField));
		for (int i = 0; i < 4; ++i) {
			spell.components[i] = number(FirstComponentField + i);
			spell.component_counts[i] = number(FirstCountField + i);
			spell.focus_items[i] = number(FirstFocusItemField + i);
		}
		for (int i = 0; i < 15; ++i)
			spell.class_levels[i] = static_cast<uint8_t>(number(FirstClassField + i));
		// An empty field is ParserGetIntField's atoi(""), 0, not the constructor's default.
		spell.casting_anim = static_cast<uint8_t>(number(CastingAnimField));
		spell.target_anim = static_cast<uint8_t>(number(TargetAnimField));
		spell.travel_type = static_cast<uint8_t>(number(TravelTypeField));
		spell.effect = number(EffectField);
		spell.new_effect = number(NewEffectField);
		spell.icon = number(IconField);
		spell.deletable = number(DeletableField) != 0;
		spell.recourse = fields.size() > RecourseField ? number(RecourseField) : 0;
		spell.id = std::atoi(fields[0].c_str());
		m_spells[spell.id] = std::move(spell);
	}
	return !m_spells.empty();
}

bool SpellInfo::HasSpa(int spa) const
{
	for (uint8_t effect : spas)
		if (effect == spa)
			return true;
	return false;
}

const SpellInfo *SpellFile::Find(int id) const
{
	if (id < 1 || id > 3999)
		return nullptr;
	auto it = m_spells.find(id);
	return it != m_spells.end() ? &it->second : nullptr;
}
