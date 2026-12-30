import com.google.gson.Gson;
import com.google.gson.reflect.TypeToken;
import it.unimi.dsi.fastutil.floats.FloatConsumer;
import it.unimi.dsi.fastutil.objects.Object2FloatOpenHashMap;
import java.io.BufferedWriter;
import java.io.IOException;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.*;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import net.minecraft.SharedConstants;
import net.minecraft.client.OptionInstance;
import net.minecraft.client.Options;
import net.minecraft.client.resources.IndexedAssetSource;
import net.minecraft.client.resources.sounds.*;
import net.minecraft.client.sounds.*;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.resources.Identifier;
import net.minecraft.server.packs.*;
import net.minecraft.server.packs.repository.PackSource;
import net.minecraft.server.packs.resources.*;
import net.minecraft.sounds.SoundEvent;
import net.minecraft.sounds.SoundSource;
import net.minecraft.util.GsonHelper;
import net.minecraft.util.RandomSource;
import net.minecraft.util.profiling.InactiveProfiler;
import net.minecraft.util.profiling.ProfilerFiller;
import net.minecraft.util.valueproviders.ConstantFloat;
import net.minecraft.world.phys.Vec3;

// dev/tools/oracle.sh Sounds dev/packs.txt build/sound/sounds.tsv [dev/assets.txt | assets폴더 index]
public class Sounds {
    static final long[] SEEDS = {0, 1, -1, 123456789, Long.MIN_VALUE + 13};
    static final PackType CLIENT = PackType.CLIENT_RESOURCES;
    static BufferedWriter out;
    static int events, math, decoded;

    static void row(Object... values) throws IOException {
        for (int i = 0; i < values.length; i++) {
            if (i != 0) out.write('\t');
            out.write(values[i] instanceof Boolean b ? (b ? "1" : "0") : values[i].toString());
        }
        out.write('\n');
    }

    static Field field(Class<?> owner, String name) throws Exception {
        Field f = owner.getDeclaredField(name);
        f.setAccessible(true);
        return f;
    }

    static Method method(Class<?> owner, String name, Class<?>... params) throws Exception {
        Method m = owner.getDeclaredMethod(name, params);
        m.setAccessible(true);
        return m;
    }

    // 생성자가 장치 검색과 작업 스레드를 시작하므로 검사하는 메서드에 필요한 필드만 채운다.
    static <T> T headless(Class<T> type) throws Exception {
        Class<?> unsafe = Class.forName("sun.misc.Unsafe");
        Object allocator = field(unsafe, "theUnsafe").get(null);
        return type.cast(method(unsafe, "allocateInstance", Class.class).invoke(allocator, type));
    }

    static PackLocationInfo location(String name) {
        return new PackLocationInfo(name, Component.literal(name), PackSource.BUILT_IN, Optional.empty());
    }

    static PackResources openPack(String name, Path path) throws IOException {
        var loc = location(name);
        var pack = new PathPackResources(loc, path);
        // 설명의 채팅 코덱은 전체 레지스트리를 요구하므로 소리에 필요한 오버레이만 읽는다.
        var meta = pack.getMetadataSection(OverlayMetadataSection.forPackType(CLIENT));
        if (meta == null) return pack;
        List<PackResources> overlays = new ArrayList<>();
        for (var dir : meta.overlaysForVersion(SharedConstants.getCurrentVersion().packVersion(CLIENT)))
            overlays.add(new PathPackResources(loc, path.resolve(dir)));
        return new OverlayedPackResources(pack, overlays);
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        String[] asset = args.length == 4 ? new String[]{args[2], args[3]}
            : Files.readString(Path.of(args.length == 3 ? args[2] : "dev/assets.txt")).strip().split("\t");
        var index = new FixedPathPackResources.Builder();
        index.exposeNamespace(List.of("minecraft", "realms"));
        index.pushPathForType(CLIENT, IndexedAssetSource.createIndexFs(Path.of(asset[0]), asset[1]));
        List<PackResources> base = new ArrayList<>();
        try (var writer = Files.newBufferedWriter(Path.of(args[1]))) {
            out = writer;
            for (String line : Files.readAllLines(Path.of(args[0]))) {
                if (line.isBlank()) continue;
                String[] c = line.split("\t");
                boolean vanilla = base.isEmpty();
                List<PackResources> stack = new ArrayList<>(base);
                stack.add(openPack(c[0], Path.of(c[1])));
                if (vanilla) {
                    stack.add(index.build(location("assets")));
                    base.addAll(stack);
                }
                try (var resources = new MultiPackResourceManager(CLIENT, stack)) {
                    checkPack(c[0], resources, vanilla);
                }
            }
            checkMath();
            row("T", events, math, decoded);
        }
        System.out.println("정답 선택 " + events + " 계산 " + math + " Ogg " + decoded);
        System.exit(0);
    }

    @SuppressWarnings("unchecked")
    static void checkPack(String pack, ResourceManager resources, boolean vanilla) throws Exception {
        var manager = headless(SoundManager.class);
        Object prep = method(SoundManager.class, "prepare", ResourceManager.class, ProfilerFiller.class)
            .invoke(manager, resources, InactiveProfiler.INSTANCE);
        var registry = field(prep.getClass(), "registry").get(prep);
        field(SoundManager.class, "registry").set(manager, registry);
        var files = (Map<Identifier, Resource>)field(prep.getClass(), "soundCache").get(prep);
        var ids = new TreeSet<>(manager.getAvailableSounds());
        if (ids.isEmpty()) throw new IOException("소리 목록이 비어 있음 " + pack);
        for (var id : ids) {
            var subtitle = manager.getSoundEvent(id).getSubtitle();
            String key = subtitle == null ? "-" : ((TranslatableContents)subtitle.getContents()).getKey();
            for (long seed : SEEDS) {
                var instance = new SimpleSoundInstance(id, SoundSource.MASTER, 1, 1, RandomSource.create(seed),
                    false, 0, SoundInstance.Attenuation.LINEAR, 0, 0, 0, false);
                // 26.4 는 고를 소리가 없으면 아예 틀지 않는다. 그 줄에는 26.3 의 EMPTY_SOUND 가 가졌던 값을 적는다
                boolean empty = !instance.resolveAndSelectSound(manager);
                Sound s = empty ? null : instance.getSound();
                row("E", pack, id, seed, empty ? "-" : s.getPath(), empty ? 1F : instance.getVolume(), empty ? 1F : instance.getPitch(),
                    !empty && s.shouldStream(), empty ? 16 : s.getAttenuationDistance(), !empty && s.shouldPreload(), key);
                events++;
            }
        }
        Set<Identifier> sample = new TreeSet<>();
        if (vanilla) {
            var paths = new ArrayList<>(new TreeSet<>(files.keySet()));
            Collections.shuffle(paths, new Random(263));
            sample.addAll(paths.subList(0, 320));
        } else {
            files.forEach((path, file) -> { if (file.sourcePackId().equals(pack)) sample.add(path); });
            addReferences(resources, pack, sample);
            sample.retainAll(files.keySet()); // 없는 파일은 바닐라도 등록 단계에서 제외한다.
        }
        // 메모리를 아끼고 매번 같은 순서로 적기 위해 디코딩만 세 작업자에게 맡긴다.
        try (var pool = Executors.newFixedThreadPool(3)) {
            List<Future<Track>> jobs = new ArrayList<>();
            for (var path : sample) jobs.add(pool.submit(() -> decode(pack, path, files.get(path))));
            for (var job : jobs) {
                var d = job.get();
                row("D", pack, d.path(), d.frames(), d.rate(), d.channels());
                decoded++;
            }
        }
        System.out.println(pack + " 이벤트 " + ids.size() + " Ogg " + sample.size());
    }

    // 팩이 직접 제공하지 않고 다른 이벤트를 거쳐 참조한 바닐라 파일도 검사한다.
    @SuppressWarnings("unchecked")
    static void addReferences(ResourceManager resources, String pack, Set<Identifier> files) throws Exception {
        var gson = (Gson)field(SoundManager.class, "GSON").get(null);
        var type = (TypeToken<Map<String, SoundEventRegistration>>)field(SoundManager.class, "SOUND_EVENT_REGISTRATION_TYPE").get(null);
        Map<Identifier, List<Sound>> graph = new HashMap<>();
        Deque<Identifier> queue = new ArrayDeque<>();
        for (String ns : resources.getNamespaces()) {
            for (var file : resources.getResourceStack(Identifier.fromNamespaceAndPath(ns, "sounds.json"))) {
                try (var reader = file.openAsReader()) {
                    for (var entry : GsonHelper.fromJson(gson, reader, type).entrySet()) {
                        var id = Identifier.fromNamespaceAndPath(ns, entry.getKey());
                        var sounds = graph.computeIfAbsent(id, k -> new ArrayList<>());
                        if (entry.getValue().isReplace()) sounds.clear();
                        sounds.addAll(entry.getValue().getSounds());
                        if (file.sourcePackId().equals(pack)) queue.add(id);
                    }
                } catch (RuntimeException e) {
                    System.err.println(pack + " sounds.json 등록 실패 " + e);
                }
            }
        }
        Set<Identifier> visited = new HashSet<>();
        while (!queue.isEmpty()) {
            var id = queue.remove();
            if (!visited.add(id)) continue;
            for (Sound s : graph.getOrDefault(id, List.of())) {
                if (s.getType() == Sound.Type.FILE) files.add(s.getPath());
                else queue.add(s.getLocation());
            }
        }
    }

    record Track(Identifier path, long frames, int rate, int channels) {}

    static Track decode(String pack, Identifier path, Resource file) throws IOException {
        try (var in = file.open(); var stream = new JOrbisAudioStream(in)) {
            var fmt = stream.getFormat();
            long[] samples = {0};
            FloatConsumer count = value -> samples[0]++;
            while (stream.readChunk(count)) {} // 긴 곡도 PCM을 메모리에 쌓지 않는다.
            return new Track(path, samples[0] / fmt.getChannels(), (int)fmt.getSampleRate(), fmt.getChannels());
        } catch (Exception e) {
            throw new IOException(pack + " " + path, e);
        }
    }

    static OptionInstance<Double> slider(float initial) {
        return new OptionInstance<>("test", OptionInstance.noTooltip(), (label, v) -> label,
            OptionInstance.UnitDouble.INSTANCE, (double)initial, ignored -> {});
    }

    static void checkMath() throws Exception {
        var engine = headless(SoundEngine.class);
        var options = headless(Options.class);
        var sliders = new EnumMap<SoundSource, OptionInstance<Double>>(SoundSource.class);
        field(Options.class, "soundSourceVolumes").set(options, sliders);
        field(SoundEngine.class, "options").set(engine, options);
        field(SoundEngine.class, "gainBySource").set(engine, new Object2FloatOpenHashMap<SoundSource>());
        Method volume = method(SoundEngine.class, "calculateVolume", float.class, SoundSource.class);
        Method pitch = method(SoundEngine.class, "calculatePitch", SoundInstance.class);
        Method range = method(SoundEngine.class, "getRange", boolean.class, SoundInstance.Attenuation.class, float.class);
        var id = Identifier.parse("test");
        float[][] cases = {
            {1, 1, 1, 1, 1, 16}, {.72f, .83f, .68f, .38f, .7f, 23}, {.7f, .5f, 1, 4, 3.2f, 32},
            {.6f, .4f, .9f, 1.00001f, .49f, 3}, {1, .7f, 0, 2, 2, 16}, {0, 1, 1, 1, .5f, 12},
            {1, 0, 1, 1, 1, 5}, {1, 1, 1, 0, 0, 16}, {1, 1, 1, -.1f, -1, 16}
        };
        for (SoundSource source : SoundSource.values()) for (int i = 0; i < cases.length; i++) {
            float[] v = cases[i];
            sliders.put(source, slider(v[1]));
            sliders.put(SoundSource.MASTER, slider(v[0]));
            engine.updateCategoryVolume(source, v[2]);
            var event = i % 2 == 0 ? SoundEvent.createVariableRangeEvent(id) : SoundEvent.createFixedRangeEvent(id, 7.25f);
            var s = new Sound(id, ConstantFloat.of(1), ConstantFloat.of(1), 1, Sound.Type.FILE, false, false, (int)v[5]);
            var pos = new Vec3(i * 1.123456789, -i * 3.3, i * 3749999.75);
            for (var attenuation : SoundInstance.Attenuation.values()) for (boolean relative : new boolean[]{false, true}) {
                var instance = new SimpleSoundInstance(id, source, v[3], v[4], RandomSource.create(0),
                    false, 0, attenuation, pos.x, pos.y, pos.z, relative);
                field(AbstractSoundInstance.class, "sound").set(instance, s);
                var p = new Vec3(instance.getX(), instance.getY(), instance.getZ()).toVector3f();
                float distance = s.getAttenuationDistance(instance.getVolume());
                row("M", source.ordinal(), v[0], v[1], v[2], v[3], v[4], pos.x, pos.y, pos.z,
                    instance.getAttenuation() == SoundInstance.Attenuation.LINEAR, instance.isRelative(), s.getAttenuationDistance(),
                    volume.invoke(engine, instance.getVolume(), source), pitch.invoke(engine, instance), distance,
                    range.invoke(null, instance.isRelative(), instance.getAttenuation(), distance), p.x, p.y, p.z,
                    event.fixedRange().map(Object::toString).orElse("-"), event.getRange(v[3]));
                math++;
            }
        }
    }
}
