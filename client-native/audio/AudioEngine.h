// SPDX-License-Identifier: MIT
#pragma once
// Platform-neutral sound output on miniaudio.
//
// One mixer (48 kHz, 32-bit float), voices in buses with their own volume,
// 3D position sound for effects. Files come through a reader callback (packs,
// disk, an asset store), so this layer knows nothing about EterPack or
// Windows. Short sounds are decoded once and kept in memory; music is decoded
// while it plays.
//
// Formats: WAV (PCM/ADPCM), MP3, FLAC built in, OGG Vorbis via stb_vorbis,
// Ogg Opus via libopusfile. More decoders are added with
// AddDecoderBackend().
//
// Coordinates: right-handed like the game's camera (D3DXMatrixLookAtRH).
// All calls come from one thread (the game loop).

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace m2audio
{
	enum class Bus : uint8_t
	{
		Music,
		Effects,
		Voice,
		Interface,
		Ambience,
		Count,
	};

	struct Vec3
	{
		float x = 0.0f, y = 0.0f, z = 0.0f;
	};

	// reads a whole file; false if it does not exist
	using FileReader = std::function<bool(const char* path, std::vector<uint8_t>& data)>;

	// 0 = no voice; ids are never reused for a different sound (generation)
	using VoiceId = int32_t;

	struct PlayParams
	{
		Bus bus = Bus::Effects;
		float volume = 1.0f;		// voice volume, multiplied with the bus
		int loops = 1;				// 0 = endless
		bool stream = false;		// decode while playing (music)
		bool positional = false;	// 3D; position relative to the listener
		Vec3 position;
		float minDistance = 1.0f;	// full volume up to here, then inverse falloff
		float maxDistance = 100.0f;
	};

	class Engine
	{
	public:
		static constexpr uint32_t kSampleRate = 48000;

		Engine();
		~Engine();
		Engine(const Engine&) = delete;
		Engine& operator=(const Engine&) = delete;

		bool Init(FileReader reader, uint32_t maxVoices = 128);
		// no sound device: the mix is pulled with Render() (tests, recording)
		bool InitOffline(FileReader reader, uint32_t channels = 2, uint32_t maxVoices = 128);
		// offline only: mixes frameCount frames into out (interleaved float)
		uint64_t Render(float* out, uint64_t frameCount);
		void Shutdown();
		bool IsReady() const;

		VoiceId Play(const char* path, const PlayParams& params);
		void Stop(VoiceId id);
		void StopBus(Bus bus);
		bool IsPlaying(VoiceId id) const;
		void SetVolume(VoiceId id, float volume);
		void SetPosition(VoiceId id, const Vec3& position);

		void SetBusVolume(Bus bus, float volume);
		float GetBusVolume(Bus bus) const;

		void SetListener(const Vec3& position, const Vec3& forward, const Vec3& up);

		// once per frame: frees finished voices, repeats counted loops
		void Update();

		// loudest output sample (0..1+) since the last call: level meter, tests
		float TakeOutputPeak();

		struct Stats
		{
			uint32_t activeVoices = 0;
			uint64_t played = 0;		// voices started since Init
			size_t cachedSounds = 0;
			size_t cacheBytes = 0;
		};
		Stats GetStats() const;

		// decoded sounds in memory; the least recently used go first
		void SetCacheLimit(size_t bytes);
		void ClearCache();

		// extra decoder for all later loads: a const ma_decoding_backend_vtable*
		// (e.g. a further codec). Call before the first Play.
		static void AddDecoderBackend(const void* vtable);

		// where errors go (default: stderr); each broken file is reported once
		static void SetLogger(std::function<void(const char*)> log);

		// output device facts for the log
		std::string Describe() const;

	private:
		struct Impl;
		std::unique_ptr<Impl> m;
	};
}
