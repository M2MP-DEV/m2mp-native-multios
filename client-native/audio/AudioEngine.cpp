// SPDX-License-Identifier: MIT
#include "AudioEngine.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <unordered_map>

// miniaudio folder on the include path (M2N_MINIAUDIO_DIR); a caller may have included both already
#ifndef miniaudio_h
#include "miniaudio.h"
#endif
#ifndef miniaudio_libopus_h
#include "extras/decoders/libopus/miniaudio_libopus.h"
#endif

namespace m2audio
{
	namespace
	{
		std::function<void(const char*)>& Logger()
		{
			static std::function<void(const char*)> s_log;
			return s_log;
		}

		void Log(const char* text)
		{
			if (Logger())
				Logger()(text);
			else
				std::fprintf(stderr, "%s\n", text);
		}

		std::vector<ma_decoding_backend_vtable*>& DecoderBackends()
		{
			// Ogg Opus built in (libopusfile); more with AddDecoderBackend()
			static std::vector<ma_decoding_backend_vtable*> s_backends{ ma_decoding_backend_libopus };
			return s_backends;
		}

		ma_decoder_config DecoderConfig(ma_format format = ma_format_f32)
		{
			// at the mixer rate; music in float, cached effects in 16 bit (half the memory)
			ma_decoder_config config = ma_decoder_config_init(format, 0, Engine::kSampleRate);
			auto& backends = DecoderBackends();
			if (!backends.empty())
			{
				config.ppCustomBackendVTables = backends.data();
				config.customBackendCount = static_cast<ma_uint32>(backends.size());
			}
			return config;
		}

		std::string CacheKey(const char* path)
		{
			std::string key(path ? path : "");
			for (char& c : key)
			{
				if (c == '\\')
					c = '/';
				else if (c >= 'A' && c <= 'Z')
					c = static_cast<char>(c - 'A' + 'a');
			}
			return key;
		}

		float Clamp01(float v)
		{
			return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
		}

		// a sound decoded into memory, shared by all voices that play it
		struct Pcm
		{
			std::vector<int16_t> frames;	// 16 bit at the mixer rate: half the memory of float
			ma_uint32 channels = 0;
			uint64_t lastUse = 0;

			size_t Bytes() const { return frames.size() * sizeof(int16_t); }
			ma_uint64 FrameCount() const { return channels ? frames.size() / channels : 0; }
		};

		struct Voice
		{
			bool used = false;
			uint32_t generation = 0;
			Bus bus = Bus::Effects;
			int loopsLeft = 1;		// 0 = endless
			ma_sound sound{};
			// source: a decoded buffer or a decoder over the file bytes
			std::shared_ptr<Pcm> pcm;
			ma_audio_buffer_ref buffer{};
			std::vector<uint8_t> fileBytes;
			std::unique_ptr<ma_decoder> decoder;
		};

		constexpr int kIndexBits = 10;	// up to 1024 voices
		constexpr int32_t kIndexMask = (1 << kIndexBits) - 1;
	}

	struct Engine::Impl
	{
		FileReader reader;
		ma_engine engine{};
		bool ready = false;
		ma_sound_group groups[static_cast<size_t>(Bus::Count)]{};
		float busVolume[static_cast<size_t>(Bus::Count)]{};
		std::vector<std::unique_ptr<Voice>> voices;
		std::unordered_map<std::string, std::shared_ptr<Pcm>> cache;
		size_t cacheBytes = 0;
		size_t cacheLimit = 96u * 1024u * 1024u;
		uint64_t useCounter = 0;
		std::unordered_map<std::string, bool> missing;	// log a broken file once
		bool offline = false;
		std::atomic<float> peak{ 0.0f };	// output level, written by the audio thread
		uint64_t played = 0;

		static void OnProcess(void* user, float* frames, ma_uint64 frameCount)
		{
			Impl* self = static_cast<Impl*>(user);
			const ma_uint64 n = frameCount * ma_engine_get_channels(&self->engine);
			float p = 0.0f;
			for (ma_uint64 i = 0; i < n; ++i)
			{
				const float a = frames[i] < 0.0f ? -frames[i] : frames[i];
				if (a > p)
					p = a;
			}
			float old = self->peak.load(std::memory_order_relaxed);
			while (p > old && !self->peak.compare_exchange_weak(old, p, std::memory_order_relaxed))
				;
		}

		bool Start(FileReader fileReader, uint32_t maxVoices, uint32_t offlineChannels);

		Voice* Find(VoiceId id)
		{
			if (id <= 0)
				return nullptr;
			const size_t index = static_cast<size_t>(id & kIndexMask);
			if (index >= voices.size())
				return nullptr;
			Voice* v = voices[index].get();
			if (!v->used || v->generation != static_cast<uint32_t>(id >> kIndexBits))
				return nullptr;
			return v;
		}

		void Release(Voice& v)
		{
			if (!v.used)
				return;
			ma_sound_uninit(&v.sound);
			if (v.decoder)
			{
				ma_decoder_uninit(v.decoder.get());
				v.decoder.reset();
			}
			v.fileBytes.clear();
			v.fileBytes.shrink_to_fit();
			v.pcm.reset();
			v.used = false;
		}

		void ReportOnce(const std::string& key, const char* what)
		{
			if (!missing.emplace(key, true).second)
				return;
			char text[512];
			std::snprintf(text, sizeof(text), "m2audio: %s: %s", what, key.c_str());
			Log(text);
		}

		std::shared_ptr<Pcm> Load(const char* path)
		{
			const std::string key = CacheKey(path);
			auto it = cache.find(key);
			if (it != cache.end())
			{
				it->second->lastUse = ++useCounter;
				return it->second;
			}

			std::vector<uint8_t> bytes;
			if (!reader || !reader(path, bytes) || bytes.empty())
			{
				ReportOnce(key, "file not found");
				return nullptr;
			}

			ma_decoder_config config = DecoderConfig(ma_format_s16);
			ma_decoder decoder;
			if (ma_decoder_init_memory(bytes.data(), bytes.size(), &config, &decoder) != MA_SUCCESS)
			{
				ReportOnce(key, "unknown sound format");
				return nullptr;
			}

			auto pcm = std::make_shared<Pcm>();
			pcm->channels = decoder.outputChannels;
			ma_uint64 total = 0;
			if (ma_decoder_get_length_in_pcm_frames(&decoder, &total) == MA_SUCCESS && total > 0)
				pcm->frames.reserve(static_cast<size_t>(total) * pcm->channels);

			int16_t chunk[8192];
			const ma_uint64 chunkFrames = sizeof(chunk) / sizeof(int16_t) / (pcm->channels ? pcm->channels : 1);
			for (;;)
			{
				ma_uint64 read = 0;
				const ma_result r = ma_decoder_read_pcm_frames(&decoder, chunk, chunkFrames, &read);
				pcm->frames.insert(pcm->frames.end(), chunk, chunk + read * pcm->channels);
				if (r != MA_SUCCESS || read < chunkFrames)
					break;
			}
			ma_decoder_uninit(&decoder);

			if (pcm->FrameCount() == 0)
			{
				ReportOnce(key, "empty sound");
				return nullptr;
			}

			pcm->frames.shrink_to_fit();
			pcm->lastUse = ++useCounter;
			cacheBytes += pcm->Bytes();
			cache.emplace(key, pcm);
			Trim();
			return pcm;
		}

		void Trim()
		{
			while (cacheBytes > cacheLimit)
			{
				// least recently used sound that no voice plays right now
				auto victim = cache.end();
				for (auto it = cache.begin(); it != cache.end(); ++it)
				{
					if (it->second.use_count() > 1)
						continue;
					if (victim == cache.end() || it->second->lastUse < victim->second->lastUse)
						victim = it;
				}
				if (victim == cache.end())
					return;
				cacheBytes -= victim->second->Bytes();
				cache.erase(victim);
			}
		}

		Voice* FreeSlot(size_t& index)
		{
			for (size_t i = 0; i < voices.size(); ++i)
			{
				Voice& v = *voices[i];
				if (v.used && v.loopsLeft != 0 && ma_sound_at_end(&v.sound))
					Release(v);	// finished but not yet collected by Update()
				if (!v.used)
				{
					index = i;
					return &v;
				}
			}
			return nullptr;
		}
	};

	void Engine::SetLogger(std::function<void(const char*)> log)
	{
		Logger() = std::move(log);
	}

	void Engine::AddDecoderBackend(const void* vtable)
	{
		if (vtable)
			DecoderBackends().push_back(const_cast<ma_decoding_backend_vtable*>(static_cast<const ma_decoding_backend_vtable*>(vtable)));
	}

	Engine::Engine() : m(std::make_unique<Impl>())
	{
		for (float& v : m->busVolume)
			v = 1.0f;
	}

	Engine::~Engine()
	{
		Shutdown();
	}

	bool Engine::Init(FileReader reader, uint32_t maxVoices)
	{
		return m->Start(std::move(reader), maxVoices, 0);
	}

	bool Engine::InitOffline(FileReader reader, uint32_t channels, uint32_t maxVoices)
	{
		return m->Start(std::move(reader), maxVoices, channels ? channels : 2);
	}

	uint64_t Engine::Render(float* out, uint64_t frameCount)
	{
		if (!m->ready || !m->offline)
			return 0;
		ma_uint64 read = 0;
		ma_engine_read_pcm_frames(&m->engine, out, frameCount, &read);
		return read;
	}

	bool Engine::Impl::Start(FileReader fileReader, uint32_t maxVoices, uint32_t offlineChannels)
	{
		Impl* m = this;
		if (m->ready)
			return true;

		m->reader = std::move(fileReader);
		m->offline = offlineChannels != 0;

		ma_engine_config config = ma_engine_config_init();
		config.sampleRate = kSampleRate;	// the engine always mixes in 32-bit float
		config.listenerCount = 1;
		if (m->offline)
		{
			config.noDevice = MA_TRUE;
			config.channels = offlineChannels;
		}
		config.onProcess = &Impl::OnProcess;
		config.pProcessUserData = this;
		if (ma_engine_init(&config, &m->engine) != MA_SUCCESS)
		{
			Log("m2audio: no sound device");
			return false;
		}

		for (size_t i = 0; i < static_cast<size_t>(Bus::Count); ++i)
		{
			ma_sound_group_init(&m->engine, 0, nullptr, &m->groups[i]);
			ma_sound_group_set_volume(&m->groups[i], m->busVolume[i]);
		}

		ma_engine_listener_set_world_up(&m->engine, 0, 0.0f, 0.0f, 1.0f);	// the game's up is +z

		maxVoices = std::min<uint32_t>(std::max<uint32_t>(maxVoices, 8), kIndexMask + 1);
		m->voices.clear();
		for (uint32_t i = 0; i < maxVoices; ++i)
			m->voices.push_back(std::make_unique<Voice>());

		m->ready = true;
		return true;
	}

	void Engine::Shutdown()
	{
		if (!m->ready)
			return;
		for (auto& v : m->voices)
			m->Release(*v);
		m->voices.clear();
		for (auto& g : m->groups)
			ma_sound_group_uninit(&g);
		ma_engine_uninit(&m->engine);
		ClearCache();
		m->ready = false;
	}

	bool Engine::IsReady() const
	{
		return m->ready;
	}

	VoiceId Engine::Play(const char* path, const PlayParams& params)
	{
		if (!m->ready || !path || !*path)
			return 0;

		size_t index = 0;
		Voice* v = m->FreeSlot(index);
		if (!v)
			return 0;	// all voices busy: drop, like Miles did

		ma_uint32 flags = 0;
		if (!params.positional)
			flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
		ma_sound_group* group = &m->groups[static_cast<size_t>(params.bus)];

		ma_data_source* source = nullptr;
		if (params.stream)
		{
			if (!m->reader || !m->reader(path, v->fileBytes) || v->fileBytes.empty())
			{
				m->ReportOnce(CacheKey(path), "file not found");
				v->fileBytes.clear();
				return 0;
			}
			ma_decoder_config config = DecoderConfig();
			v->decoder = std::make_unique<ma_decoder>();
			if (ma_decoder_init_memory(v->fileBytes.data(), v->fileBytes.size(), &config, v->decoder.get()) != MA_SUCCESS)
			{
				m->ReportOnce(CacheKey(path), "unknown sound format");
				v->decoder.reset();
				v->fileBytes.clear();
				return 0;
			}
			source = v->decoder.get();
		}
		else
		{
			v->pcm = m->Load(path);
			if (!v->pcm)
				return 0;
			ma_audio_buffer_ref_init(ma_format_s16, v->pcm->channels, v->pcm->frames.data(), v->pcm->FrameCount(), &v->buffer);
			v->buffer.sampleRate = kSampleRate;
			source = &v->buffer;
		}

		if (ma_sound_init_from_data_source(&m->engine, source, flags, group, &v->sound) != MA_SUCCESS)
		{
			if (v->decoder)
			{
				ma_decoder_uninit(v->decoder.get());
				v->decoder.reset();
			}
			v->fileBytes.clear();
			v->pcm.reset();
			return 0;
		}

		v->used = true;
		v->generation = (v->generation + 1) & 0x1FFFFF;
		if (v->generation == 0)
			v->generation = 1;
		v->bus = params.bus;
		v->loopsLeft = params.loops < 0 ? 1 : params.loops;

		ma_sound_set_volume(&v->sound, Clamp01(params.volume));
		ma_sound_set_looping(&v->sound, v->loopsLeft == 0 ? MA_TRUE : MA_FALSE);
		if (params.positional)
		{
			ma_sound_set_attenuation_model(&v->sound, ma_attenuation_model_inverse);
			ma_sound_set_min_distance(&v->sound, params.minDistance);
			ma_sound_set_max_distance(&v->sound, params.maxDistance);
			ma_sound_set_rolloff(&v->sound, 1.0f);
			ma_sound_set_doppler_factor(&v->sound, 0.0f);
			ma_sound_set_position(&v->sound, params.position.x, params.position.y, params.position.z);
		}
		ma_sound_start(&v->sound);
		++m->played;

		return static_cast<VoiceId>((v->generation << kIndexBits) | static_cast<uint32_t>(index));
	}

	void Engine::Stop(VoiceId id)
	{
		if (Voice* v = m->Find(id))
			m->Release(*v);
	}

	void Engine::StopBus(Bus bus)
	{
		for (auto& v : m->voices)
			if (v->used && v->bus == bus)
				m->Release(*v);
	}

	bool Engine::IsPlaying(VoiceId id) const
	{
		Voice* v = m->Find(id);
		return v && !ma_sound_at_end(&v->sound);
	}

	void Engine::SetVolume(VoiceId id, float volume)
	{
		if (Voice* v = m->Find(id))
			ma_sound_set_volume(&v->sound, Clamp01(volume));
	}

	void Engine::SetPosition(VoiceId id, const Vec3& p)
	{
		if (Voice* v = m->Find(id))
			ma_sound_set_position(&v->sound, p.x, p.y, p.z);
	}

	void Engine::SetBusVolume(Bus bus, float volume)
	{
		const size_t i = static_cast<size_t>(bus);
		if (i >= static_cast<size_t>(Bus::Count))
			return;
		m->busVolume[i] = Clamp01(volume);
		if (m->ready)
			ma_sound_group_set_volume(&m->groups[i], m->busVolume[i]);
	}

	float Engine::GetBusVolume(Bus bus) const
	{
		const size_t i = static_cast<size_t>(bus);
		return i < static_cast<size_t>(Bus::Count) ? m->busVolume[i] : 0.0f;
	}

	void Engine::SetListener(const Vec3& position, const Vec3& forward, const Vec3& up)
	{
		if (!m->ready)
			return;
		ma_engine_listener_set_position(&m->engine, 0, position.x, position.y, position.z);
		ma_engine_listener_set_direction(&m->engine, 0, forward.x, forward.y, forward.z);
		ma_engine_listener_set_world_up(&m->engine, 0, up.x, up.y, up.z);
	}

	void Engine::Update()
	{
		if (!m->ready)
			return;
		for (auto& p : m->voices)
		{
			Voice& v = *p;
			if (!v.used || v.loopsLeft == 0 || !ma_sound_at_end(&v.sound))
				continue;
			if (v.loopsLeft > 1)
			{
				--v.loopsLeft;
				// stop first: start() rewinds and clears the end flag only on a stopped sound
				ma_sound_stop(&v.sound);
				ma_sound_start(&v.sound);
				continue;
			}
			m->Release(v);
		}
	}

	float Engine::TakeOutputPeak()
	{
		return m->peak.exchange(0.0f, std::memory_order_relaxed);
	}

	Engine::Stats Engine::GetStats() const
	{
		Stats s;
		for (const auto& v : m->voices)
			if (v->used)
				++s.activeVoices;
		s.played = m->played;
		s.cachedSounds = m->cache.size();
		s.cacheBytes = m->cacheBytes;
		return s;
	}

	void Engine::SetCacheLimit(size_t bytes)
	{
		m->cacheLimit = bytes;
		m->Trim();
	}

	void Engine::ClearCache()
	{
		for (auto it = m->cache.begin(); it != m->cache.end();)
		{
			if (it->second.use_count() > 1)
			{
				++it;
				continue;
			}
			m->cacheBytes -= it->second->Bytes();
			it = m->cache.erase(it);
		}
	}

	std::string Engine::Describe() const
	{
		if (!m->ready)
			return "no sound device";
		ma_device* device = ma_engine_get_device(&m->engine);
		char text[512];
		std::snprintf(text, sizeof(text), "miniaudio %s, %s, device \"%s\", %u Hz mix (device %u Hz), %u channels, float",
			MA_VERSION_STRING,
			device ? ma_get_backend_name(device->pContext->backend) : "offline",
			device ? device->playback.name : "-",
			ma_engine_get_sample_rate(&m->engine),
			device ? device->sampleRate : 0,
			ma_engine_get_channels(&m->engine));
		return text;
	}
}
