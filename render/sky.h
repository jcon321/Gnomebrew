#pragma once

// The sky from sky.s3d: for sky type N, LAYERN1 is the dome and LAYERN3 the
// cloud layer. Both are small domes drawn around the camera before the zone,
// so only direction matters. Both drift, each at its own speed, and each vertex is
// colored by its height and the time of day (sky_colors.h; t3dInitSky, t3dPaintSky).

#include "zone_scene.h"

#include <memory>

namespace render
{
	// sky.s3d and its textures, read once (InitWorld's) and kept from zone to zone: each zone's Sky
	// takes its type's layers from them.
	struct SkyFiles
	{
		bool Open(const std::string &eq_dir, std::string &error);
		bool opened = false;
		PfsArchive archive;
		WldFile wld;
		TextureCache textures;
	};

	class Sky
	{
	public:
		// Before Load: the files to read into, or already read, shared with other skies; one of its
		// own otherwise.
		void SetFiles(std::shared_ptr<SkyFiles> files)
		{
			if (files)
				m_files = std::move(files);
		}
		bool Load(const std::string &eq_dir, int type, std::string &error);
		bool Loaded() const { return !m_layers.empty(); }
		const TextureCache &Textures() const { return m_files->textures; } // for Renderer::Prepare
		// Draws into a pass whose camera sits at the origin. `dual`: t3dSetSkyDualLayer, the cloud
		// layer (LAYERn3) too (t3dPaintSky draws it only then).
		// `period`: the day's, 0..60 (DayLight::period).
		void Draw(Renderer &renderer, uint64_t now_ms, float period, bool dual = true);
		uint32_t HorizonColor(float period) const; // fills below the dome

	private:
		std::shared_ptr<SkyFiles> m_files = std::make_shared<SkyFiles>();
		// One material of LAYERn<number> (1 the dome, 3 the clouds).
		struct Layer
		{
			int number = 1;
			std::string material;
			StaticMesh mesh;
			std::vector<float> base_u;
			std::vector<int> heights; // each vertex's column in SkyColors
			double drift = 0;         // texture widths a millisecond
			bool shared = false;      // in both layers: moved on twice when both are drawn
		};
		static uint32_t Color(float period, int height); // 0x00RRGGBB
		std::vector<Layer> m_layers;
		uint32_t m_horizon = 0;
	};
}
