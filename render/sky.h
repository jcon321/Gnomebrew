#pragma once

// The sky from sky.s3d: for sky type N, LAYERN1 is the dome and LAYERN3 the
// cloud layer. Both are small domes drawn around the camera before the zone,
// so only direction matters; the clouds drift.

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
		void Draw(Renderer &renderer, uint64_t now_ms, bool dual = true);
		uint32_t HorizonColor() const { return m_horizon; } // fills below the dome

	private:
		std::shared_ptr<SkyFiles> m_files = std::make_shared<SkyFiles>();
		std::vector<StaticMesh> m_layers;
		std::vector<std::vector<float>> m_base_uvs; // per layer, for the cloud drift
		std::vector<int> m_numbers;                 // per layer, its LAYERn<number> (1 the dome, 3 the clouds)
		uint32_t m_horizon = 0;
	};
}
