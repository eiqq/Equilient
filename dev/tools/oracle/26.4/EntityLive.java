// dev/tools/oracle.sh EntityLive data/entity_live_packets.tsv
import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.function.Predicate;
import com.mojang.authlib.GameProfile;
import io.netty.buffer.Unpooled;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.joml.Quaternionf;
import net.minecraft.SharedConstants;
import net.minecraft.client.Minecraft;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.player.*;
import net.minecraft.core.*;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.particles.ParticleOptions;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.network.PacketProcessor;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.game.*;
import net.minecraft.network.syncher.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.sounds.*;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.RandomSource;
import net.minecraft.world.*;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.damagesource.DamageSources;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.ai.attributes.*;
import net.minecraft.world.entity.boss.enderdragon.EndCrystal;
import net.minecraft.world.flag.FeatureFlags;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import net.minecraft.world.level.*;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.border.WorldBorder;
import net.minecraft.world.level.chunk.*;
import net.minecraft.world.level.chunk.status.ChunkStatus;
import net.minecraft.world.level.entity.EntityTickList;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.phys.*;
import net.minecraft.world.phys.shapes.VoxelShape;
import net.minecraft.world.scores.Scoreboard;
import com.google.gson.JsonParser;
import com.mojang.blaze3d.vertex.*;
import com.mojang.serialization.JsonOps;
import java.lang.reflect.*;
import java.util.function.Consumer;
import net.minecraft.client.model.Model;
import net.minecraft.client.model.geom.ModelLayers;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.client.renderer.feature.FlameFeatureRenderer;
import net.minecraft.client.renderer.feature.ShadowFeatureRenderer;
import net.minecraft.client.renderer.feature.LeashFeatureRenderer;
import net.minecraft.client.renderer.rendertype.RenderTypes;
import net.minecraft.client.model.geom.EntityModelSet;
import net.minecraft.client.renderer.MapRenderer;
import net.minecraft.client.renderer.SubmitNodeCollector;
import net.minecraft.client.renderer.entity.*;
import net.minecraft.client.renderer.entity.player.AvatarRenderer;
import net.minecraft.client.renderer.entity.state.*;
import net.minecraft.client.renderer.rendertype.RenderType;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import net.minecraft.client.renderer.texture.UvMapping;
import net.minecraft.client.renderer.texture.TextureAtlas;
import net.minecraft.client.renderer.texture.TextureAtlasSprite;
import net.minecraft.client.resources.model.EquipmentAssetManager;
import net.minecraft.client.resources.model.EquipmentClientInfo;
import net.minecraft.client.resources.palette.PalettedTextureManager;
import net.minecraft.core.Direction;
import net.minecraft.core.component.DataComponents;
import net.minecraft.core.registries.Registries;
import net.minecraft.resources.Identifier;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.entity.npc.villager.*;
import net.minecraft.world.item.ItemDisplayContext;
import net.minecraft.world.item.component.SwingAnimation;
import net.minecraft.world.item.equipment.trim.*;
import org.lwjgl.system.MemoryUtil;
import net.minecraft.client.renderer.block.BlockModelResolver;
import net.minecraft.client.renderer.block.BlockModelRenderState;
import net.minecraft.client.renderer.block.model.BlockDisplayContext;
import net.minecraft.client.renderer.item.ItemModelResolver;
import net.minecraft.network.chat.Component;
import com.mojang.datafixers.util.Pair;

@SuppressWarnings({"unchecked","rawtypes"})
public class EntityLive implements InvocationHandler {
    static <T> T empty(Class<T> t) throws Exception {
        var u = Class.forName("sun.misc.Unsafe");
        var f = u.getDeclaredField("theUnsafe");
        f.setAccessible(true);
        return t.cast(u.getMethod("allocateInstance", Class.class).invoke(f.get(null), t));
    }
    static Field declared(Class<?> type, String name) throws Exception {
        for (Class<?> c = type; c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {}
        }
        throw new NoSuchFieldException(name);
    }
    static void set(Object obj, String name, Object v) throws Exception {
        declared(obj.getClass(), name).set(obj, v);
    }
    static Minecraft mc;
    static ClientPacketListener wire;
    static final Map<UUID,PlayerInfo> profiles = new HashMap<>();
    static class Quiet extends net.minecraft.client.sounds.SoundManager {
        Quiet() { super(null); }
        @Override public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance sound) {
            return net.minecraft.client.sounds.SoundEngine.PlayResult.NOT_STARTED;
        }
        @Override public void queueTickingSound(net.minecraft.client.resources.sounds.TickableSoundInstance sound) {}
    }
    static World world;
    static RegistryAccess.Frozen registries;
    static BufferedWriter out;
    static StreamCodec play;
    static EntityTickList ticking;
    static int packets;

    // 그리기·소리·청크 저장소만 비우고 패킷 처리와 엔티티 틱은 실제 클라이언트에 맡긴다.
    static class World extends ClientLevel {
        Map<Integer, Entity> entities;
        Map<Long, BlockState> blocks;
        LevelChunk chunk;
        Map<Long,LevelChunk> chunks;
        long time;
        boolean art;
        @Override public boolean shouldTickDeath(Entity e) { return true; }
        @Override public boolean isThundering() { return false; }
        @Override public void playLocalSound(Entity e,SoundEvent s,SoundSource source,float volume,float pitch) {}
        @Override public <T extends Entity> List<T> getEntitiesOfClass(Class<T> type,AABB box,Predicate<? super T> filter) {
            return entities.values().stream().filter(type::isInstance).map(type::cast).filter(e -> box.intersects(e.getBoundingBox()) && filter.test(e)).toList();
        }
        World() { super(null,null,null,null,0,0,null,0); }
        @Override public void addEntity(Entity e) { entities.put(e.getId(),e); ticking.add(e); }
        @Override public Entity getEntity(int id) { return entities.get(id); }
        @Override public List<AbstractClientPlayer> players() {
            return entities.values().stream().filter(e -> e instanceof AbstractClientPlayer).map(e -> (AbstractClientPlayer)e).toList();
        }
        @Override public boolean isClientSide() { return true; }
        @Override public int getHeight(net.minecraft.world.level.levelgen.Heightmap.Types type,int x,int z) { return 0; }
        @Override public Holder<net.minecraft.world.level.biome.Biome> getBiome(BlockPos pos) { return null; }
        @Override public CardinalLighting cardinalLighting() { return CardinalLighting.DEFAULT; }
        @Override public net.minecraft.world.level.lighting.LevelLightEngine getLightEngine() { return net.minecraft.world.level.lighting.LevelLightEngine.EMPTY; }
        @Override public void addAlwaysVisibleParticle(ParticleOptions p,double x,double y,double z,double a,double b,double c) {}
        @Override public void addAlwaysVisibleParticle(ParticleOptions p,boolean force,double x,double y,double z,double a,double b,double c) {}
        @Override public int getBrightness(LightLayer layer, BlockPos pos) { return art ? (layer == LightLayer.SKY ? 11+pos.getY() : 6+pos.getX()-pos.getZ())&15 : layer == LightLayer.SKY ? 11 : 6; }
        @Override public int getMinY() { return -64; }
        @Override public int getHeight() { return 384; }
        @Override public long getGameTime() { return time; }
        @Override public boolean isRainingAt(BlockPos pos) { return false; }
        @Override public int getRawBrightness(BlockPos pos,int skyDarken) { return 15-skyDarken; }
        @SuppressWarnings("deprecation")
        @Override public float getLightLevelDependentMagicValue(BlockPos pos) { return 1; }
        @Override public ChunkAccess getChunk(int x, int z, ChunkStatus s, boolean load) { return chunks.getOrDefault(ChunkPos.pack(x,z),chunk); }
        @Override public BlockGetter getChunkForCollisions(int x, int z) { return this; }
        @Override public boolean hasChunk(int x, int z) { return true; }
        @Override public BlockState getBlockState(BlockPos p) { return blocks.getOrDefault(p.asLong(), Blocks.AIR.defaultBlockState()); }
        @Override public FluidState getFluidState(BlockPos p) { return getBlockState(p).getFluidState(); }
        @Override public List<Entity> getEntities(Entity e, AABB b, Predicate<? super Entity> test) {
            return entities.values().stream().filter(x -> x != e && b.intersects(x.getBoundingBox()) && test.test(x)).toList();
        }
        @Override public List<VoxelShape> getEntityCollisions(Entity e, AABB b) { return List.of(); }
        @Override public void addParticle(ParticleOptions p,double x,double y,double z,double a,double b,double c) {}
        @Override public void playLocalSound(double x,double y,double z,SoundEvent s,SoundSource source,float v,float p,boolean delay) {}
        @Override public void playSeededSound(Entity e,double x,double y,double z,Holder<SoundEvent> s,SoundSource source,float v,float p,long seed) {}
        @Override public void playSeededSound(Entity e,Entity other,Holder<SoundEvent> s,SoundSource source,float v,float p,long seed) {}
    }
    static <T> Registry<T> registry(HolderLookup.RegistryLookup<T> domain) {
        var r = new MappedRegistry<T>((net.minecraft.resources.ResourceKey)domain.key(),domain.registryLifecycle());
        domain.listElements().sorted(Comparator.comparing(h -> h.key().identifier().toString())).forEach(h -> Registry.register(r,h.key(),h.value()));
        return r.freeze();
    }
    static void setup() throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        Stubs.fill();
        var lookup = VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(DataComponentInitializers.PendingComponents::apply);
        var builtins = RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY);
        var packs = ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        try (var resources = new MultiPackResourceManager(PackType.SERVER_DATA,packs.openAllSelected())) {
            TagLoader.loadTagsForExistingRegistries(resources,builtins).forEach(t -> t.apply());
        }
        List<Registry<?>> regs = new ArrayList<>();
        builtins.registries().forEach(r -> regs.add(r.value()));
        for (var r : lookup.listRegistries().toList()) {
            String k = r.key().identifier().getPath();
            if (sync(k)) regs.add(registry(r));
        }
        registries = new RegistryAccess.ImmutableRegistryAccess(regs).freeze();
        play = GameProtocols.CLIENTBOUND_TEMPLATE.bind(RegistryFriendlyByteBuf.decorator(registries)).codec();
        mc = empty(Minecraft.class);
        set(mc,"instance",mc);
        set(mc,"packetProcessor",new PacketProcessor(Thread.currentThread()));
        world = empty(World.class);
        mc.level = world;
        mc.player = empty(LocalPlayer.class);
        set(mc.player,"bb",new AABB(1e6,1e6,1e6,1e6+1,1e6+1,1e6+1));
        wire = empty(ClientPacketListener.class);
        set(wire,"minecraft",mc);
        set(wire,"level",world);
        set(wire,"enabledFeatures",FeatureFlags.VANILLA_SET);
        set(wire,"scoreboard",new Scoreboard());
        set(wire,"removedPlayerVehicleId",OptionalInt.empty());
        set(world,"registryAccess",registries);
        set(world,"minecraft",mc);
        set(world,"connection",wire);
        set(world,"isClientSide",true);
        set(world,"random",RandomSource.create(19));
        set(world,"soundSeedGenerator",world.getRandom());
        // 26.4 는 다친 소리를 낼 때 피해의 태그를 본다 (LivingEntity.getHurtSoundForDamage)
        set(world,"damageSources",new DamageSources(new RegistryAccess.ImmutableRegistryAccess(List.of(registry(lookup.lookupOrThrow(Registries.DAMAGE_TYPE))))));
        var data = new ClientLevel.ClientLevelData(Difficulty.NORMAL,false,false);
        set(world,"levelData",data);
        set(world,"clientLevelData",data);
        set(world,"tickRateManager",new TickRateManager());
        set(world,"worldBorder",new WorldBorder());
        set(world,"environmentAttributes",EnvironmentAttributeSystem.builder().build());
        world.entities = new LinkedHashMap<>();
        world.blocks = new HashMap<>();
        world.chunks = new HashMap<>();
        world.chunk = chunk();
        set(world,"tickingEntities",ticking = new EntityTickList());
    }
    static LevelChunk chunk() throws Exception {
        var chunk = empty(LevelChunk.class);
        var sections = new LevelChunkSection[world.getSectionsCount()];
        for (int i=0;i<sections.length;i++)
            sections[i]=new LevelChunkSection(new PalettedContainer<>(Blocks.AIR.defaultBlockState(), Strategy.createForBlockStates(Block.BLOCK_STATE_REGISTRY)),null);
        set(chunk,"levelHeightAccessor",world);
        set(chunk,"sections",sections);
        return chunk;
    }

    static final int LIGHT = 0xb00060;
    static final Map<String, EntityType<?>> types = new TreeMap<>();
    static Map<?, EntityRendererProvider<?>> providers;
    static EntityRendererProvider.Context context;
    static int cases, draws, vertices;
    static final List<Throwable> failures = new ArrayList<>();
    static boolean debug;
    static DataOutputStream raw;
    static final CameraRenderState camera = new CameraRenderState();
    final int order;
    final List<String> submitted;
    final SubmitNodeCollector collector = (SubmitNodeCollector) Proxy.newProxyInstance(getClass().getClassLoader(),
        new Class<?>[]{SubmitNodeCollector.class}, this);
    String skin;

    EntityLive() { order = 0; submitted = new ArrayList<>(); }
    // order(n)은 원래 수집기를 바꾸지 않는다. 제출 목록만 공유한다.
    EntityLive(EntityLive parent, int order) {
        this.order = order;
        submitted = parent.submitted;
        skin = parent.skin;
    }

    static Object field(Object o, String key) throws Exception {
        Class<?> owner = o instanceof Class<?> c ? c : o.getClass();
        Field f = owner.getDeclaredField(key);
        f.setAccessible(true);
        return f.get(o instanceof Class<?> ? null : o);
    }

    // 생성자가 GPU를 요구하는 객체는 submit에서 읽는 필드만 채운다.
    static void put(Object o, String k, Object value) throws Exception {
        Field f = (o instanceof Class<?> c ? c : o.getClass()).getDeclaredField(k);
        f.setAccessible(true);
        f.set(o instanceof Class<?> ? null : o, value);
    }

    static TextureAtlasSprite sprite(float u, float v, float u1, float v1) throws Exception {
        var s = empty(TextureAtlasSprite.class);
        put(s, "atlasLocation", Identifier.withDefaultNamespace("textures/atlas/paintings.png"));
        put(s, "u0", u); put(s, "v0", v); put(s, "u1", u1); put(s, "v1", v1);
        return s;
    }

    static void windowState() throws Exception {

        var game = empty(net.minecraft.client.renderer.GameRenderer.class);
        var state = new net.minecraft.client.renderer.state.GameRenderState();
        state.windowRenderState.appropriateLineWidth = 2;
        put(game,"gameRenderState",state);
        put(mc,"gameRenderer",game);
        put(mc,"font",new net.minecraft.client.gui.Font(null) {
            @Override public int width(net.minecraft.network.chat.FormattedText text) { return 48; }
        });

    }

    // GPU에 올리는 단계만 대체한다. 무늬와 팔레트 선택은 장비 렌더러가 한다.
    static class Palette extends PalettedTextureManager {
        Palette() { super(null, null); }
        @Override public Handle getOrPrepare(Identifier base, Identifier palette) {
            return new Handle() {
                public Identifier textureLocation() { return Identifier.withDefaultNamespace(base.getPath() + "/" + palette.getPath()); }
                public float getU(float t) { return .25f + t * .375f; }
                public float getV(float t) { return .5f + t * .25f; }
            };
        }
    }

    static class Equipment extends EquipmentAssetManager {
        Equipment() throws Exception {
            var table = new HashMap<Identifier, EquipmentClientInfo>();
            try (var files = Files.list(Path.of("dev/ref/vanilla/assets/minecraft/equipment"))) {
                for (var p : files.filter(p -> p.toString().endsWith(".json")).toList()) {
                    var id = Identifier.withDefaultNamespace(p.getFileName().toString().replace(".json", ""));
                    table.put(id, EquipmentClientInfo.CODEC.parse(JsonOps.INSTANCE, JsonParser.parseString(Files.readString(p))).getOrThrow());
                }
            }
            apply(table, null, null);
        }
    }

    // 렌더 타입을 prepare하면 GPU가 필요하므로 등록된 바인딩만 읽는다.
    String textures(RenderType rt) throws Exception {
        var bindings = (Map<String,?>)field(field(rt, "state"), "textures");
        var result = new ArrayList<String>();
        for (String key : new TreeSet<>(bindings.keySet())) {
            String id = field(bindings.get(key), "location").toString();
            String name = id.equals(skin) ? "skin" : id.replaceFirst("^minecraft:", "");
            result.add((key.equals("Sampler0") ? "" : key + "=") + name);
        }
        return result.isEmpty() ? "-" : String.join(",", result);
    }

    void record(RenderType rt, boolean model, Consumer<VertexConsumer> render) throws Exception {
        int phase = rt.hasBlending() && (!model || !rt.forceSolidModelPhase()) ? (model ? 2 : 5) : 0;
        if (rt.isOutline()) phase = 11;
        if (rt == RenderTypes.waterMask()) phase = 9;
        record(rt, phase, model ? 2 : 6, render);
    }

    void record(RenderType rt, int phase, int kind, Consumer<VertexConsumer> render) throws Exception {
        String pipeline = OldNames.pipeline(rt);
        int capacity = 1 << 17;
        try (var buf = new ByteBufferBuilder(capacity)) {
            MemoryUtil.memSet(buf.reserve(capacity), 0, capacity);
            buf.build().close();
            var builder = new BufferBuilder(buf, rt.primitiveTopology(), rt.format());
            render.accept(builder);
            try (var mesh = builder.build()) {
                byte[] bytes = mesh == null ? new byte[0] : new byte[mesh.vertexBuffer().remaining()];
                if (mesh != null) mesh.vertexBuffer().get(bytes);
                long h = 0xcbf29ce484222325L;
                for (byte b : bytes) h = (h ^ (b & 255)) * 0x100000001b3L;
                submitted.add(order + ":" + phase + ":" + kind + ":" + pipeline + ":" + textures(rt) + ":" + (rt.sortOnUpload() ? 1 : 0)
                    + ":" + rt.format().getVertexSize() + ":" + bytes.length + ":" + Long.toHexString(h));
                if (debug) {
                    raw.writeInt(cases);
                    raw.writeInt(submitted.size());
                    raw.writeInt(bytes.length);
                    raw.write(bytes);
                }
                vertices += bytes.length / rt.format().getVertexSize();
                ++draws;
            }
        }
    }

    // 아이템·블록·글자 콜백에는 양쪽 모두 같은 비대칭 기준 모델을 둔다.
    void probe(PoseStack stack, String id, int light, int overlay) throws Exception {
        var root = context.bakeLayer(ModelLayers.ARROW);
        record(RenderTypes.entityCutout(Identifier.withDefaultNamespace("probe/" + id)), true,
            b -> root.render(stack, b, light, overlay));
    }

    static void invokeRenderer(Object renderer, String name, Object... args) {
        try {
            Class<?> owner = renderer instanceof Class<?> c ? c : renderer.getClass();
            for (Method method : owner.getDeclaredMethods()) if (method.getName().equals(name) && method.getParameterCount() == args.length) {
                method.setAccessible(true);
                method.invoke(renderer instanceof Class<?> ? null : renderer, args);
                return;
            }
            throw new NoSuchMethodException(name);
        } catch (ReflectiveOperationException e) { throw new IllegalStateException(e); }
    }

    @Override public Object invoke(Object proxy, Method m, Object[] a) throws Throwable {
        if (m.isDefault()) return InvocationHandler.invokeDefault(proxy, m, a);
        switch (m.getName()) {
            case "order": return new EntityLive(this, (int)a[0]).collector;
            case "submitFlame":
                var flame = new FlameFeatureRenderer.Submit(((PoseStack)a[0]).last().copy(), (EntityRenderState)a[1], (org.joml.Quaternionf)a[2]);
                var fire0 = sprite(.25f,.5f,.625f,.75f);
                var fire1 = sprite(.125f,.25f,.25f,.375f);
                record(RenderTypes.entityCutoutCull((Identifier)field(TextureAtlas.class, "LOCATION_BLOCKS")), 0, 1,
                    b -> invokeRenderer(new FlameFeatureRenderer(), "prepare", flame, b, fire0, fire1));
                break;
            case "submitShadow":
                var shadow = new ShadowFeatureRenderer.Submit(((PoseStack)a[0]).last().pose(), (float)a[1], (List)a[2]);
                record((RenderType)field(ShadowFeatureRenderer.class, "SHADOW_RENDER_TYPE"), 1, 0,
                    b -> invokeRenderer(new ShadowFeatureRenderer(), "prepare", shadow, b));
                break;
            case "submitLeash":
                var line = (EntityRenderState.LeashState)a[1];
                var matrix = new org.joml.Matrix4f(((PoseStack)a[0]).last().pose()).translate((float)line.offset.x,(float)line.offset.y,(float)line.offset.z);
                var d = line.end.subtract(line.start).toVector3f();
                float scale = net.minecraft.util.Mth.invSqrt(d.x*d.x + d.z*d.z) * .05f / 2;
                record(RenderTypes.leash(), 0, 4, b -> {
                    for (int pass=0; pass<2; ++pass) for (int i=0; i<=24; ++i)
                        invokeRenderer(LeashFeatureRenderer.class, "addVertexPair", b, matrix, d.x,d.y,d.z,
                            pass == 0 ? .05f : 0f, d.z*scale, d.x*scale, pass == 0 ? i : 24-i, pass == 1, line);
                });
                break;
            case "submitNameTag":
                if (a[1] instanceof Vec3 at) {
                    var stack = (PoseStack)a[0];
                    stack.pushPose();
                    stack.translate(at.x,at.y+.5,at.z);
                    stack.rotate(camera.orientation);
                    stack.scale(.025f,-.025f,.025f);
                    probe(stack,"name/"+((Component)a[3]).getString()+"/"+a[4]+"/"+a[2],(int)a[5],10<<16);
                    stack.popPose();
                }
                break;
            case "submitText":
                probe((PoseStack)a[0], "map_label", (int)a[6], 10 << 16);
                break;
            case "submitItem":
                probe((PoseStack)a[0], ((ItemDisplayContext)a[1]).getSerializedName() + "/" + ((int[])a[5])[0] + "/" + ((int[])a[5])[1], (int)a[2], (int)a[3]);
                break;
            case "submitBlockModel":
                probe((PoseStack)a[0], "block/" + ((int[])a[3])[0], (int)a[4], (int)a[5]);
                break;
            case "submitMovingBlock":
                probe((PoseStack)a[0], "block/" + Block.getId(((net.minecraft.client.renderer.block.MovingBlockRenderState)a[1]).blockState), LIGHT, 10 << 16);
                break;
            case "submitModel":
                Model model = (Model)a[0];
                model.setupAnim(a[1]);
                RenderType rt = (RenderType)a[3];
                if (!rt.isOutline()) record(rt, true, b -> model.renderToBuffer((PoseStack)a[2],
                    a[7] == null ? b : ((UvMapping)a[7]).wrap(b), (int)a[4], (int)a[5], (int)a[6]));
                RenderType outline = rt.isOutline() ? rt : rt.outline().orElse(null);
                if ((int)a[8] != 0 && outline != null) record(outline, true, b -> model.renderToBuffer((PoseStack)a[2],
                    a[7] == null ? b : ((UvMapping)a[7]).wrap(b), 15728880, 10 << 16, (int)a[8]));
                break;
            case "submitCustomGeometry":
                record((RenderType)a[1], false, b -> ((SubmitNodeCollector.CustomGeometryRenderer)a[2]).render(((PoseStack)a[0]).last(), b));
                break;
            default: throw new UnsupportedOperationException(m.toString());
        }
        return null;
    }

    static void packet(Packet<?> p) throws Exception {
        var bytes = Unpooled.buffer();
        play.encode(bytes,p);
        byte[] payload = new byte[bytes.readableBytes()];
        bytes.getBytes(0,payload);
        out.write("p\t" + HexFormat.of().formatHex(payload) + "\n");
        var decoded = (Packet)play.decode(bytes);
        if (bytes.isReadable()) throw new IOException("패킷 뒷부분");
        bytes.release();

        if (decoded instanceof ClientboundAddEntityPacket a) {
            if (a.getType()==EntityTypes.PLAYER) profiles.put(a.getUUID(),new PlayerInfo(new GameProfile(a.getUUID(),"test"),false) {
                @Override public net.minecraft.world.entity.player.PlayerSkin getSkin() { return net.minecraft.client.resources.DefaultPlayerSkin.getDefaultSkin(); }
            });
            decoded.handle(wire);
            Entity e = Objects.requireNonNull(world.getEntity(a.getId()));
            e.getRandom().setSeed(0);
            var rng = RandomSource.create(0);
            if (e instanceof EndCrystal crystal) crystal.time = rng.nextInt(100000);
            if (e instanceof net.minecraft.world.entity.item.ItemEntity) set(e,"bobOffs",rng.nextFloat() * (float)Math.PI * 2);
            if (e instanceof LightningBolt) { set(e,"seed",rng.nextLong()); set(e,"flashes",rng.nextInt(3)+1); }
            if (e instanceof net.minecraft.world.entity.monster.Guardian) {
                float initial = rng.nextFloat();
                set(e,"clientSideTailAnimation",initial);
                set(e,"clientSideTailAnimationO",initial);
            }
            if (e instanceof net.minecraft.world.entity.animal.squid.Squid) set(e,"tentacleSpeed",1f/(rng.nextFloat()+1f)*.2f);
        } else decoded.handle(wire);
        packets++;
    }
    static SynchedEntityData.DataValue<?> datum(Class<?> cls,String key,Object value) throws Exception {
        return SynchedEntityData.DataValue.create((EntityDataAccessor)declared(cls,key.startsWith("#")?key.substring(1):"DATA_"+key).get(null),value);
    }
    static void data(Entity e,Object... pairs) throws Exception {
        List<SynchedEntityData.DataValue<?>> list = new ArrayList<>();
        for (int i=0; i<pairs.length; i+=2) list.add(datum(e.getClass(),(String)pairs[i],pairs[i+1]));
        packet(new ClientboundSetEntityDataPacket(e.getId(),list));
    }
    static void seat(int id,int... ids) throws Exception {
        var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(),registries);
        buf.writeVarInt(id);
        buf.writeVarIntArray(ids);
        packet(ClientboundSetPassengersPacket.STREAM_CODEC.decode(buf));
        buf.release();
    }
    static void equip(Entity e,EquipmentSlot slot,ItemStack item) throws Exception {
        packet(new ClientboundSetEquipmentPacket(e.getId(),List.of(Pair.of(slot,item))));
    }
    static void event(Entity e,int id) throws Exception {
        packet(new ClientboundEntityEventPacket(e,(byte)id));
    }
    static boolean sync(String k) {
        return k.endsWith("variant") || k.endsWith("archetype") || k.startsWith("trim_") || k.equals("instrument") || k.equals("enchantment");
    }
    static final Random random = new Random(482331);
    static EntityRenderDispatcher dispatcher;
    static class ItemsProbe extends ItemModelResolver {
        ItemsProbe() { super(null); }
        @Override public void appendItemLayers(ItemStackRenderState s, ItemStack i, ItemDisplayContext c, Level l, ItemOwner o, int seed) {
            var layer = s.newLayer();
            layer.setExtents(() -> new org.joml.Vector3fc[]{new Vector3f(),new Vector3f(1)});
            layer.tintLayers().add(BuiltInRegistries.ITEM.getId(i.getItem()));
            layer.tintLayers().add(i.getCount());
        }
    }
    static class BlocksProbe extends BlockModelResolver {
        BlocksProbe() { super(null); }
        @Override public void update(BlockModelRenderState s, BlockState b, BlockDisplayContext c) {
            block(s,Block.getId(b));
        }
        @Override public void updateForItemFrame(BlockModelRenderState s, boolean glow, boolean map) {
            block(s,Block.BLOCK_STATE_REGISTRY.size()+(glow?2:0)+(map?1:0));
        }
        void block(BlockModelRenderState s, int id) {
            s.clear();
            s.setupModel(new Matrix4f(),false).add(null);
            s.tintLayers().add(id);
        }
    }
    static void prepare() throws Exception {
        setup();
        windowState();
        net.minecraft.client.entity.ClientMannequin.registerOverrides(null);
        dispatcher = empty(EntityRenderDispatcher.class);
        var cam = new net.minecraft.client.Camera();
        set(mc.gameRenderer,"mainCamera",cam);
        var options = empty(net.minecraft.client.Options.class);
        set(options,"cameraType",net.minecraft.client.CameraType.THIRD_PERSON_BACK);
        set(mc,"options",options);
        set(dispatcher,"options",options);
        set(mc.player,"connection",wire);
        set(mc.player,"level",world);
        set(mc.player,"gameProfile",new GameProfile(new UUID(123,0),"me"));
        set(wire,"playerInfoMap",profiles);
        set(wire,"seenPlayers",new HashMap<>());
        set(mc,"soundManager",empty(Quiet.class));
        context = new EntityRendererProvider.Context(dispatcher,new BlocksProbe(),new ItemsProbe(),empty(MapRenderer.class),
            new MultiPackResourceManager(PackType.CLIENT_RESOURCES,List.of(new net.minecraft.server.packs.PathPackResources(
                new net.minecraft.server.packs.PackLocationInfo("vanilla",Component.literal("vanilla"),net.minecraft.server.packs.repository.PackSource.BUILT_IN,Optional.empty()),
                Path.of("dev/ref/vanilla")))),EntityModelSet.vanilla(), new Equipment(), null, mc.font, null, empty(Palette.class));
        EntityRender.loadProviders();
        providers = EntityRender.providers;
        for (var type : BuiltInRegistries.ENTITY_TYPE) types.put(BuiltInRegistries.ENTITY_TYPE.getKey(type).getPath(),type);
        for (var entry : registries.registries().sorted(Comparator.comparing(x -> x.key().identifier().toString())).toList()) {
            Registry r = entry.value();
            var key = entry.key().identifier().getPath();
            if (!sync(key)) continue;
            out.write("r\t"+key);
            for (int i=0;i<r.size();++i) out.write("\t"+r.getKey(r.byId(i)));
            out.write("\n");
        }
        net.minecraft.util.Util.setTimeSource(() -> world.time * 50000000L);
    }
    static int humanoidCases(String name, Entity e, int n) throws Exception {
        boolean avatar = name.equals("player") || name.equals("mannequin");
        boolean player = name.equals("player");
        if (avatar) {
            var patterns = registries.lookupOrThrow(Registries.TRIM_PATTERN);
            var materials = registries.lookupOrThrow(Registries.TRIM_MATERIAL);
            int trimCount = Math.max(patterns.size(),materials.size());
            int firstItem = 27 + trimCount;
            int extra = firstItem + BuiltInRegistries.ITEM.size()/2;
            int count = player ? extra - 2 + 3 : 20;
            if (n < 2 || n > count + 1) return count;
            if (n >= extra) {
                if (n == extra+1) {
                    var bow = new ItemStack(Items.CROSSBOW);
                    var quick = net.minecraft.world.item.enchantment.Enchantments.QUICK_CHARGE;
                    bow.enchant(registries.lookupOrThrow(Registries.ENCHANTMENT).getOrThrow(quick),3);
                    equip(e,EquipmentSlot.MAINHAND,bow);
                    data(e,"LIVING_ENTITY_FLAGS",(byte)1);
                } else {
                    boolean off = n != extra;
                    var spear = new ItemStack(Items.DIAMOND_SPEAR);
                    equip(e,off ? EquipmentSlot.OFFHAND : EquipmentSlot.MAINHAND,spear);
                    packet(new ClientboundSwingAnimationPacket(e.getId(),off ? InteractionHand.OFF_HAND : InteractionHand.MAIN_HAND,
                        Objects.requireNonNull(spear.get(DataComponents.ATTACK_ANIMATION))));
                }
                return count;
            }
            if (n >= firstItem) {
                // 공기를 뺀 모든 아이템을 두 손에 하나씩 보낸다.
                int i = 1 + 2*(n-firstItem);
                equip(e,EquipmentSlot.MAINHAND,new ItemStack(BuiltInRegistries.ITEM.byId(i)));
                if (i+1 < BuiltInRegistries.ITEM.size())
                    equip(e,EquipmentSlot.OFFHAND,new ItemStack(BuiltInRegistries.ITEM.byId(i+1)));
                return count;
            }
            data(e,"PLAYER_MAIN_HAND",n%2==0 ? HumanoidArm.RIGHT : HumanoidArm.LEFT,
                "PLAYER_MODE_CUSTOMISATION",(byte)random.nextInt(128));
            if (n <= 10) {
                var use = List.of(Items.BOW,Items.TRIDENT,Items.SHIELD,Items.SPYGLASS,Items.BRUSH,Items.GOAT_HORN,
                    Items.CROSSBOW,Items.APPLE,Items.DIAMOND_SPEAR).get(n-2);
                boolean off = n%3 == 0;
                equip(e,EquipmentSlot.MAINHAND,new ItemStack(off ? Items.STICK : use));
                equip(e,EquipmentSlot.OFFHAND,new ItemStack(off ? use : Items.TORCH));
                data(e,"LIVING_ENTITY_FLAGS",(byte)(off ? 3 : 1));
                if (n == 10) event(e,2);
            } else if (n == 11) {
                var crossbow = new ItemStack(Items.CROSSBOW);
                crossbow.set(DataComponents.CHARGED_PROJECTILES,
                    net.minecraft.world.item.component.ChargedProjectiles.ofNonEmpty(List.of(new ItemStack(Items.ARROW))));
                equip(e,EquipmentSlot.MAINHAND,crossbow);
            } else if (n == 12) {
                data(e,"ARROW_COUNT_ID",2,"STINGER_COUNT_ID",3);
            } else if (n == 13) {
                var helmet = new ItemStack(Items.LEATHER_HELMET);
                helmet.set(DataComponents.DYED_COLOR,new net.minecraft.world.item.component.DyedItemColor(random.nextInt(1<<24)));
                helmet.set(DataComponents.ENCHANTMENT_GLINT_OVERRIDE,true);
                equip(e,EquipmentSlot.HEAD,helmet);
                equip(e,EquipmentSlot.CHEST,new ItemStack(Items.DIAMOND_CHESTPLATE));
                equip(e,EquipmentSlot.LEGS,new ItemStack(Items.GOLDEN_LEGGINGS));
                equip(e,EquipmentSlot.FEET,new ItemStack(Items.IRON_BOOTS));
            } else if (n == 14) {
                equip(e,EquipmentSlot.CHEST,new ItemStack(Items.ELYTRA));
                data(e,"SHARED_FLAGS_ID",(byte)128,"POSE",Pose.FALL_FLYING);
            } else if (n <= 21) {
                var head = List.of(Items.SKELETON_SKULL,Items.WITHER_SKELETON_SKULL,Items.CREEPER_HEAD,Items.DRAGON_HEAD,
                    Items.PIGLIN_HEAD,Items.ZOMBIE_HEAD,Items.CARVED_PUMPKIN).get(n-15);
                equip(e,EquipmentSlot.HEAD,new ItemStack(head));
            } else if (n < 27) {
                data(e,"SHOULDER_PARROT_LEFT",OptionalInt.of(n-22),"SHOULDER_PARROT_RIGHT",OptionalInt.of(26-n));
            } else {
                int index = n - 27;
                var armor = new ItemStack(Items.IRON_CHESTPLATE);
                armor.set(DataComponents.TRIM,new ArmorTrim(materials.wrapAsHolder(materials.byId(index%materials.size())),
                    patterns.wrapAsHolder(patterns.byId(index%patterns.size()))));
                armor.set(DataComponents.ENCHANTMENT_GLINT_OVERRIDE,index%2==0);
                equip(e,EquipmentSlot.CHEST,armor);
            }
            return count;
        }
        int count = switch (name) {
            case "armor_stand" -> 5;
            case "piglin" -> 6;
            case "pillager", "illusioner" -> 4;
            case "zombie", "husk", "zombie_villager", "zombified_piglin", "drowned", "piglin_brute", "giant",
                 "skeleton", "wither_skeleton", "stray", "bogged", "parched", "vindicator", "evoker" -> 3;
            case "witch", "ravager" -> 2;
            default -> 0;
        };
        if (n < 2 || n > count + 1) return count;
        switch (name) {
            case "armor_stand" -> {
                data(e,"CLIENT_FLAGS",(byte)new int[]{4,5,12,16,21}[n-2]);
                for (var part : List.of("HEAD","BODY","LEFT_ARM","RIGHT_ARM","LEFT_LEG","RIGHT_LEG"))
                    data(e,part+"_POSE",new Rotations(random.nextFloat()*120-60,random.nextFloat()*150-75,random.nextFloat()*120-60));
                equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.DIAMOND_AXE));
                equip(e,EquipmentSlot.CHEST,new ItemStack(n%2==0 ? Items.IRON_CHESTPLATE : Items.ELYTRA));
                equip(e,EquipmentSlot.FEET,new ItemStack(Items.IRON_BOOTS));
                if (n == 2) event(e,32);
            }
            case "witch" -> equip(e,EquipmentSlot.MAINHAND,new ItemStack(n == 2 ? Items.POTION : Items.STICK));
            case "ravager" -> event(e,n == 2 ? 4 : 39);
            case "evoker", "illusioner", "vindicator", "pillager" -> {
                if (n == 2) data(e,"MOB_FLAGS_ID",(byte)6);
                if (n == 3) data(e,"#IS_CELEBRATING",true);
                if (name.equals("pillager")) {
                    equip(e,EquipmentSlot.MAINHAND,new ItemStack(n <= 3 ? Items.IRON_AXE : Items.CROSSBOW));
                    if (n == 5) data(e,"#IS_CHARGING_CROSSBOW",true,"LIVING_ENTITY_FLAGS",(byte)1);
                } else if (!name.equals("vindicator")) {
                    equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.BOW));
                    if (n == 4) data(e,"SPELL_CASTING_ID",(byte)1);
                    if (n == 5) data(e,"SHARED_FLAGS_ID",(byte)32,"MOB_FLAGS_ID",(byte)4);
                } else equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.IRON_AXE));
            }
            default -> {
                if (n <= 4) {
                    data(e,"MOB_FLAGS_ID",(byte)(n == 3 ? 6 : 4));
                    var active = switch (name) {
                        case "drowned" -> Items.TRIDENT;
                        case "skeleton", "wither_skeleton", "stray", "bogged", "parched" -> Items.BOW;
                        default -> Items.IRON_SWORD;
                    };
                    equip(e,EquipmentSlot.MAINHAND,new ItemStack(n == 4 ? Items.IRON_SPEAR : active));
                    equip(e,EquipmentSlot.HEAD,new ItemStack(Items.IRON_HELMET));
                    if (n == 3) {
                        if (name.equals("bogged")) data(e,"SHEARED",true);
                        if (name.equals("skeleton")) data(e,"STRAY_CONVERSION_ID",true);
                        if (name.equals("zombie_villager")) data(e,"CONVERTING_ID",true);
                        if (name.equals("zombie")) data(e,"DROWNED_CONVERSION_ID",true);
                        if (e instanceof net.minecraft.world.entity.monster.zombie.Zombie || name.equals("piglin")) data(e,"BABY_ID",true);
                    }
                } else if (n == 5) data(e,"IS_DANCING",true);
                else if (n == 6) equip(e,EquipmentSlot.OFFHAND,new ItemStack(Items.GOLD_INGOT));
                else {
                    equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.CROSSBOW));
                    data(e,"IS_CHARGING_CROSSBOW",true,"LIVING_ENTITY_FLAGS",(byte)1);
                }
            }
        }
        return count;
    }
    static EntityRenderer renderer(String name, Entity e) throws Exception {
        if (name.equals("player") || name.equals("mannequin")) return new AvatarRenderer(context,false);
        if (!name.equals("painting")) return providers.get(e.getType()).create(context);
        var r = empty(PaintingRenderer.class);
        var atlas = empty(TextureAtlas.class);
        var sprites = new HashMap<Identifier,TextureAtlasSprite>();
        for (var v : registries.lookupOrThrow(Registries.PAINTING_VARIANT)) {
            int code = v.assetId().toString().hashCode();
            float u=(code & 255)/256f, t=((code >>> 8)&255)/256f;
            sprites.put(v.assetId(),sprite(u,t,u+1/256f,t+1/256f));
        }
        sprites.put(Identifier.withDefaultNamespace("back"),sprite(.125f,.25f,.25f,.375f));
        put(atlas,"texturesByName",sprites);
        set(r,"entityRenderDispatcher",dispatcher);
        set(r,"paintingsAtlas",atlas);
        return r;
    }
    // GPU 업로드만 생략하고 지도 수신, 모델 선택, 추출과 제출은 그대로 거친다.
    static class MapTexturesProbe extends net.minecraft.client.resources.MapTextureManager {
        MapTexturesProbe() { super(null); }
        @Override public void update(net.minecraft.world.level.saveddata.maps.MapId id, net.minecraft.world.level.saveddata.maps.MapItemSavedData data) {}
        @Override public Identifier prepareMapTexture(net.minecraft.world.level.saveddata.maps.MapId id, net.minecraft.world.level.saveddata.maps.MapItemSavedData data) {
            return Identifier.withDefaultNamespace("map/"+id.id());
        }
    }
    static void sendMap(net.minecraft.world.level.saveddata.maps.MapId id) throws Exception {
        var manager = new MapTexturesProbe();
        set(mc,"mapTextureManager",manager);
        set(context.getMapRenderer(),"mapTextureManager",manager);
        var patch = new net.minecraft.world.level.saveddata.maps.MapItemSavedData.MapPatch(2,7,2,1,new byte[]{5,9});
        packet(new ClientboundMapItemDataPacket(id,(byte)1,false,List.of(),patch));
    }
    static int objectCases(String name, Entity e, int n) throws Exception {
        boolean boat = name.endsWith("_boat") || name.endsWith("_raft");
        boolean cart = name.endsWith("minecart");
        int count = boat ? 3 : cart ? (name.equals("furnace_minecart") || name.equals("tnt_minecart") ? 3 : 2) : switch (name) {
            case "cushion" -> net.minecraft.world.item.DyeColor.values().length;
            case "item", "ominous_item_spawner" -> 9;
            case "item_frame", "glow_item_frame" -> 14;
            case "experience_orb" -> 11;
            case "fishing_bobber" -> 4;
            case "arrow", "trident", "end_crystal", "tnt" -> 2;
            case "spectral_arrow", "wither_skull", "firework_rocket", "evoker_fangs", "eye_of_ender",
                 "egg", "ender_pearl", "experience_bottle", "snowball", "splash_potion", "lingering_potion",
                 "fireball", "small_fireball" -> 1;
            default -> 0;
        };
        int i = n - 2;
        if (i < 0 || i >= count) return count;
        if (boat || cart) {
            data(e,"ID_HURT",6,"ID_HURTDIR",-1,"ID_DAMAGE",4f + random.nextFloat()*3);
            if (i == 1) packet(new ClientboundHurtAnimationPacket(e.getId(),-41f));
            if (boat) {
                spawn("player",11,0);
                seat(e.getId(),11);
                data(e,"ID_PADDLE_LEFT",i != 1,"ID_PADDLE_RIGHT",i != 0,"ID_BUBBLE_TIME",i == 2 ? 39 : 0);
            } else if (i < 2) {
                data(e,"ID_CUSTOM_DISPLAY_BLOCK",Optional.of((i == 0 ? Blocks.EMERALD_BLOCK : Blocks.STONE).defaultBlockState()),
                    "ID_DISPLAY_OFFSET",i == 0 ? -4 : 15);
            } else if (name.equals("furnace_minecart")) data(e,"ID_FUEL",true);
            else event(e,70);
        } else switch(name) {
            case "item", "ominous_item_spawner" ->
                data(e,"ITEM",new ItemStack(Items.DIAMOND,new int[]{1,2,16,17,32,33,48,49,64}[i]));
            case "item_frame", "glow_item_frame" -> {
                if (i == 8) data(e,"ITEM",ItemStack.EMPTY);
                else if (i >= 9) {
                    set(world,"mapData",new HashMap<>());
                    var map = new ItemStack(Items.FILLED_MAP);
                    var id = new net.minecraft.world.level.saveddata.maps.MapId(37);
                    map.set(DataComponents.MAP_ID,id);
                    data(e,"ITEM",map,"ROTATION",i%8,"SHARED_FLAGS_ID",(byte)(i == 13 ? 32 : 0));
                    if (i > 9) sendMap(id);
                } else data(e,"ITEM",new ItemStack(Items.CLOCK),"ROTATION",i,"SHARED_FLAGS_ID",(byte)(i%2*32));
            }
            case "experience_orb" -> {
                int value = Integer.MAX_VALUE;
                for (int k=0;k<=i;k++) value = ExperienceOrb.getExperienceValue(value-1);
                data(e,"VALUE",value);
            }
            case "evoker_fangs" -> event(e,4);
            case "tnt" -> data(e,"BLOCK_STATE_ID",(i==0 ? Blocks.TNT : Blocks.REDSTONE_BLOCK).defaultBlockState(),"FUSE_ID",i==0 ? 5 : 10);
            case "end_crystal" -> data(e,"SHOW_BOTTOM",i == 1,"BEAM_TARGET",Optional.of(new BlockPos(3,8,i==0 ? -4 : 6)));
            case "arrow" -> data(e,"#ID_EFFECT_COLOR",i==0 ? 0 : 0x83942f,"#IN_GROUND",i==0);
            case "spectral_arrow" -> data(e,"#IN_GROUND",true);
            case "trident" -> data(e,"#ID_FOIL",true,"#ID_LOYALTY",(byte)i,"#IN_GROUND",i==1);
            case "wither_skull" -> data(e,"DANGEROUS",true);
            case "firework_rocket" -> data(e,"SHOT_AT_ANGLE",true,"ID_FIREWORKS_ITEM",new ItemStack(Items.FIREWORK_ROCKET));
            case "cushion" -> data(e,"COLOR",net.minecraft.world.item.DyeColor.values()[i]);
            case "fishing_bobber" -> {
                var owner = world.getEntity(11);
                equip(owner,i%2==0 ? EquipmentSlot.MAINHAND : EquipmentSlot.OFFHAND,new ItemStack(Items.FISHING_ROD));
                data(owner,"PLAYER_MAIN_HAND",i<2 ? HumanoidArm.RIGHT : HumanoidArm.LEFT,"POSE",i<2 ? Pose.CROUCHING : Pose.STANDING);
                if (i == 3) {
                    spawn("pig",12,0);
                    data(e,"HOOKED_ENTITY",13);
                }
            }
            default -> data(e,"ITEM_STACK",new ItemStack(Items.AMETHYST_SHARD));
        }
        return count;
    }
    static void draw(EntityRenderer r, Entity e, float partial) throws Exception {
        EntityRenderState s = r.createRenderState();
        dispatcher.camera = e instanceof Display || e.getTeam()!=null ? mc.gameRenderer.mainCamera() : null;
        r.extractRenderState(e,s,partial);
        var check = new EntityLive();
        if (r instanceof AvatarRenderer a) check.skin = a.getTextureLocation((AvatarRenderState)s).toString();
        PoseStack stack = new PoseStack();
        var offset = r.getRenderOffset(s);
        stack.translate(s.x + offset.x,s.y + offset.y,s.z + offset.z);
        r.submit(s,stack,check.collector,camera);
        if (s.displayFireAnimation) check.collector.submitFlame(stack,s,net.minecraft.util.Mth.rotationAroundAxis(
            net.minecraft.util.Mth.Y_AXIS,camera.orientation,new Quaternionf()));
        if (!stack.isEmpty()) throw new IllegalStateException("포즈 불균형");
        out.write("d\t"+partial+"\t"+(check.submitted.isEmpty() ? "empty" : String.join("\t",check.submitted))+"\n");
        ++cases;
    }
    // 각 동작의 시작점은 서버 패킷이다. 생성자에서 무작위로 고른 직업도 서버가 확정해 보낸다.
    static int mobCases(String name, Entity e, int n) throws Exception {
        var jobs = BuiltInRegistries.VILLAGER_PROFESSION;
        int count = switch (name) {
            case "villager","zombie_villager" -> jobs.size();
            case "sniffer" -> net.minecraft.world.entity.animal.sniffer.Sniffer.State.values().length;
            case "armadillo" -> net.minecraft.world.entity.animal.armadillo.Armadillo.ArmadilloState.values().length;
            case "copper_golem" -> net.minecraft.world.entity.animal.golem.CopperGolemState.values().length;
            case "tropical_fish" -> net.minecraft.world.entity.animal.fish.TropicalFish.Pattern.values().length;
            case "horse" -> net.minecraft.world.entity.animal.equine.Variant.values().length;
            case "sheep","shulker" -> net.minecraft.world.item.DyeColor.values().length;
            case "warden" -> 8;
            case "panda","rabbit","fox" -> 7;
            case "axolotl","parrot","wolf","wither" -> 5;
            case "llama","trader_llama","bee","breeze","cat" -> 4;
            case "creeper","frog","salmon","pufferfish","iron_golem","piglin","camel","camel_husk" -> 3;
            case "creaking","guardian","elder_guardian","ravager","sulfur_cube","goat","strider" -> 2;
            case "ocelot","polar_bear","turtle","pig","mooshroom","happy_ghast","ghast","mule","donkey",
                 "skeleton_horse","zombie_horse","nautilus","zombie_nautilus","snow_golem","bat","allay",
                 "dolphin","glow_squid","slime","magma_cube","hoglin","zoglin","enderman","bogged","phantom",
                 "vex","evoker","vindicator","pillager","witch","drowned","skeleton","zombie" -> 1;
            default -> 0;
        };
        int k = n - 2;
        if (k < 0 || k >= count) {
            if (name.equals("zombie_villager")) data(e, "VILLAGER_DATA", new VillagerData(
                BuiltInRegistries.VILLAGER_TYPE.getOrThrow(VillagerType.PLAINS), jobs.getOrThrow(VillagerProfession.NONE), 1));
            return count;
        }
        var rng = new Random(7193L * name.hashCode() + k);
        var dye = net.minecraft.world.item.DyeColor.values()[rng.nextInt(16)];
        switch (name) {
            case "villager","zombie_villager" -> {
                var types = BuiltInRegistries.VILLAGER_TYPE;
                data(e, "VILLAGER_DATA", new VillagerData(types.get(k % types.size()).orElseThrow(), jobs.get(k).orElseThrow(), 1 + k % 5));
                if (name.equals("zombie_villager")) data(e, "CONVERTING_ID", k % 2 != 0);
            }
            case "creeper" -> data(e,"IS_POWERED",k != 2,"IS_IGNITED",k == 1,"SWELL_DIR",k == 2 ? 1 : -1);
            case "cat" -> {
                if (k == 3) data(e,"POSE",Pose.CROUCHING);
                else data(e,"FLAGS_ID",(byte)(k == 0 ? 5 : 4),"COLLAR_COLOR",dye.getId(),"#IS_LYING",k == 1,"#RELAX_STATE_ONE",k == 2);
            }
            case "ocelot" -> data(e,"POSE",Pose.CROUCHING);
            case "wolf" -> {
                data(e,"FLAGS_ID",(byte)(k == 0 ? 0 : k == 1 ? 5 : 4),"ANGER_END_TIME",k == 0 ? 500L : -1L,
                    "INTERESTED_ID",k % 2 == 0,"COLLAR_COLOR",dye.getId(),"HEALTH_ID",6f);
                if (k > 1) {
                    var armor = new ItemStack(Items.WOLF_ARMOR);
                    armor.setDamageValue((k - 1) * 16);
                    equip(e,EquipmentSlot.BODY,armor);
                }
                if (k == 1) event(e,8);
            }
            case "sheep" -> {
                data(e,"WOOL_ID",(byte)(k | (k % 3 == 1 ? 16 : 0)));
                if (k == 2) data(e,"CUSTOM_NAME",Optional.of(Component.literal("jeb_")));
                if (k % 3 == 0) event(e,10);
            }
            case "bee" -> data(e,"FLAGS_ID",(byte)((k << 2) | 2),"ANGER_END_TIME",k % 2 == 1 ? 400L : -1L);
            case "rabbit" -> {
                data(e,"TYPE_ID",k == 6 ? 99 : k);
                if (k == 0) data(e,"CUSTOM_NAME",Optional.of(Component.literal("Toast")));
                if (k % 2 == 1) event(e,1);
            }
            case "fox" -> {
                data(e,"FLAGS_ID",(byte)(k == 1 ? 12 : 1 << k),"TYPE_ID",k % 2);
                if (k % 2 == 0) equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.FEATHER));
            }
            case "panda" -> data(e,"#MAIN_GENE_ID",(byte)k,"#HIDDEN_GENE_ID",(byte)k,"ID_FLAGS",(byte)(2 << (k % 4)));
            case "pig","strider","camel","camel_husk" -> {
                equip(e,EquipmentSlot.SADDLE,new ItemStack(Items.SADDLE));
                if (name.equals("strider")) data(e,"SUFFOCATING",k == 0);
                if (name.startsWith("camel")) {
                    if (k == 2) data(e,"#DASH",true);
                    else data(e,"#LAST_POSE_CHANGE_TICK",k == 0 ? -1L : 1L,"POSE",k == 0 ? Pose.SITTING : Pose.STANDING);
                }
                if (k == 0) {
                    spawn("zombie",71,0);
                    seat(e.getId(),71);
                }
            }
            case "horse","skeleton_horse","zombie_horse","mule","donkey" -> {
                data(e,"ID_FLAGS",(byte)(2 | (16 << (k % 3))));
                if (name.equals("horse")) data(e,"ID_TYPE_VARIANT",k | ((k % 5) << 8));
                if (name.equals("mule") || name.equals("donkey")) data(e,"ID_CHEST",true);
                else equip(e,EquipmentSlot.BODY,new ItemStack(Items.IRON_HORSE_ARMOR));
                equip(e,EquipmentSlot.SADDLE,new ItemStack(Items.SADDLE));
            }
            case "llama","trader_llama" -> {
                data(e,"ID_CHEST",true,"VARIANT_ID",k);
                equip(e,EquipmentSlot.BODY,new ItemStack(Items.CARPET.pick(dye)));
            }
            case "happy_ghast" -> equip(e,EquipmentSlot.BODY,new ItemStack(Items.HARNESS.pick(dye)));
            case "nautilus","zombie_nautilus" -> {
                equip(e,EquipmentSlot.BODY,new ItemStack(Items.IRON_NAUTILUS_ARMOR));
                equip(e,EquipmentSlot.SADDLE,new ItemStack(Items.SADDLE));
            }
            case "sniffer" -> data(e,"STATE",net.minecraft.world.entity.animal.sniffer.Sniffer.State.values()[k]);
            case "armadillo" -> data(e,"#ARMADILLO_STATE",net.minecraft.world.entity.animal.armadillo.Armadillo.ArmadilloState.values()[k]);
            case "copper_golem" -> {
                data(e,"#COPPER_GOLEM_STATE",net.minecraft.world.entity.animal.golem.CopperGolemState.values()[k],
                       "WEATHER_STATE",net.minecraft.world.level.block.WeatheringCopper.WeatherState.values()[k % 4]);
                equip(e,EquipmentSlot.SADDLE,new ItemStack(Items.POPPY));
                if (k % 2 == 0) equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.DIAMOND));
            }
            case "snow_golem" -> data(e,"PUMPKIN_ID",(byte)0);
            case "mooshroom" -> data(e,"TYPE",1);
            case "parrot" -> data(e,"VARIANT_ID",k,"FLAGS_ID",(byte)(k % 2));
            case "turtle" -> data(e,"#HAS_EGG",true,"#LAYING_EGG",true);
            case "goat" -> {
                if (k == 1) data(e,"POSE",Pose.LONG_JUMPING);
                else { data(e,"HAS_LEFT_HORN",false); event(e,58); }
            }
            case "polar_bear" -> data(e,"STANDING_ID",true);
            case "bat" -> data(e,"ID_FLAGS",(byte)1);
            case "ghast" -> data(e,"IS_CHARGING",true);
            case "allay" -> { data(e,"DANCING",true); equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.EMERALD)); }
            case "dolphin" -> equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.COD));
            case "glow_squid" -> data(e,"DARK_TICKS_REMAINING",10);
            case "salmon" -> data(e,"TYPE",k);
            case "pufferfish" -> data(e,"#PUFF_STATE",k);
            case "axolotl" -> data(e,"VARIANT",k,"PLAYING_DEAD",k % 2 == 0);
            case "tropical_fish" -> {
                var pattern = net.minecraft.world.entity.animal.fish.TropicalFish.Pattern.values()[k];
                data(e,"ID_TYPE_VARIANT",new net.minecraft.world.entity.animal.fish.TropicalFish.Variant(pattern,dye,
                        net.minecraft.world.item.DyeColor.values()[k]).getPackedId());
            }
            case "guardian","elder_guardian" -> {
                spawn("cow",71,0);
                data(e,"ID_ATTACK_TARGET",71,"ID_MOVING",k == 1);
            }
            case "wither" -> {
                spawn("cow",71,0);
                if (k>=2) {
                    var scale = new AttributeInstance(Attributes.SCALE,x -> {});
                    scale.setBaseValue((k-1)*.75);
                    packet(new ClientboundUpdateAttributesPacket(71,List.of(scale)));
                }
                data(e,"TARGET_B",71,"ID_INV",k == 0 ? 180 : 0,"HEALTH_ID",k == 0 ? 300f : 90f);
            }
            case "frog" -> data(e,"POSE",new Pose[]{Pose.LONG_JUMPING,Pose.CROAKING,Pose.USING_TONGUE}[k]);
            case "breeze" -> data(e,"POSE",new Pose[]{Pose.LONG_JUMPING,Pose.SHOOTING,Pose.INHALING,Pose.SLIDING}[k]);
            case "warden" -> {
                if (k < 4) { data(e,"#CLIENT_ANGER_LEVEL",20 + k * 24); event(e,new int[]{4,61,62,4}[k]); }
                else data(e,"POSE",new Pose[]{Pose.EMERGING,Pose.DIGGING,Pose.ROARING,Pose.SNIFFING}[k-4]);
            }
            case "creaking" -> { data(e,"#IS_ACTIVE",true,"#CAN_MOVE",k != 0); event(e,k == 0 ? 4 : 66); }
            case "iron_golem" -> { data(e,"HEALTH_ID",18f + k * 25); event(e,k == 0 ? 4 : 11); }
            case "ravager" -> event(e,k == 0 ? 4 : 39);
            case "hoglin","zoglin" -> event(e,4);
            case "enderman" -> data(e,"CARRY_STATE",Optional.of(Blocks.GRASS_BLOCK.defaultBlockState()));
            case "bogged" -> data(e,"SHEARED",true);
            case "phantom","magma_cube","slime" -> data(e,"#ID_SIZE",3);
            case "sulfur_cube" -> {
                data(e,"#ID_SIZE",2,"#MAX_FUSE",k == 0 ? 80 : -1);
                equip(e,EquipmentSlot.BODY,new ItemStack(k == 0 ? Items.TNT : Items.STONE));
            }
            case "shulker" -> data(e,"ATTACH_FACE_ID",Direction.values()[k % 6],"COLOR_ID",(byte)k,"PEEK_ID",(byte)(10 + rng.nextInt(91)));
            case "vex" -> data(e,"FLAGS_ID",(byte)1);
            case "evoker" -> data(e,"SPELL_CASTING_ID",(byte)1);
            case "vindicator" -> data(e,"#IS_CELEBRATING",true);
            case "witch" -> equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.POTION));
            case "pillager" -> { data(e,"MOB_FLAGS_ID",(byte)4); equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.CROSSBOW)); }
            case "piglin" -> {
                if (k == 0) data(e,"IS_DANCING",true);
                else if (k == 1) equip(e,EquipmentSlot.OFFHAND,new ItemStack(Items.GOLD_INGOT));
                else { data(e,"MOB_FLAGS_ID",(byte)4); equip(e,EquipmentSlot.MAINHAND,new ItemStack(Items.GOLDEN_SWORD)); }
            }
            case "drowned","skeleton","zombie" -> {
                data(e,"MOB_FLAGS_ID",(byte)4);
                equip(e,EquipmentSlot.MAINHAND,new ItemStack(name.equals("drowned") ? Items.TRIDENT : name.equals("skeleton") ? Items.BOW : Items.IRON_SPEAR));
            }
        }
        return count;
    }
    static Entity spawn(String name,int id,int arg) throws Exception {
        var type = types.get(name);
        packet(new ClientboundAddEntityPacket(id,new UUID(123,id),id==19?2.125:5.25,4.5,-3.375,-15,42,type,arg,Vec3.ZERO,34));
        return Objects.requireNonNull(world.getEntity(id));
    }
    static void more(String name,Entity e,List<Integer> list) throws Exception {
        if (e instanceof LivingEntity) {
            list.add(1000);
            try { declared(e.getClass(),"DATA_BABY_ID"); list.add(1001); } catch (NoSuchFieldException ignored) {}
        }
        if (name.equals("player")) {
            for (Pose p : Pose.values()) list.add(1100+p.ordinal());
            list.add(1006);
        }
        if (List.of("zombie","wolf","sheep","creeper","pig","player","armor_stand","skeleton","cow").contains(name))
            list.addAll(List.of(1002,1003,1004,1005,1007));
        if (List.of("zombie","creeper","cow","skeleton","pig","wolf").contains(name)) list.add(1008);
        if (name.equals("zombie")) for (int i=0;i<8;i++) list.add(1200+i);
        if (List.of("axolotl","salmon","squid","guardian","glow_squid","pufferfish","cod","dolphin","tropical_fish","tadpole","turtle","nautilus","frog","zombie_nautilus","oak_boat","player").contains(name)) list.add(1010);
        if (name.endsWith("item_frame")) for (int d=0;d<6;d++) list.add(1300+d);
        if (name.equals("player") || name.equals("villager")) for (int i=0;i<4;i++) list.add(1020+i);
        if (name.equals("painting")) for (int d=2;d<6;d++) list.add(1300+d);
        for (int i=0;i<2;i++) {
            var r = variants(name,i);
            if (r != null) for (int j=0;j<r.size();j++) list.add(1400+200*i+j);
        }
    }
    static Registry<?> variants(String name,int sound) {
        String key = name+(sound==1?"_sound":"")+"_variant";
        return registries.registries().filter(x -> x.key().identifier().getPath().equals(key)).findFirst().map(x -> x.value()).orElse(null);
    }
    static void special(String name,Entity e,int n) throws Exception {
        if (n==1000) {
            var scale = new AttributeInstance(Attributes.SCALE,x -> {});
            scale.setBaseValue(.625+random.nextInt(8)*.125);
            packet(new ClientboundUpdateAttributesPacket(e.getId(),List.of(scale)));
        }
        if (n==1001) data(e,"BABY_ID",true);
        if (n==1002) data(e,"CUSTOM_NAME",Optional.of(Component.literal("Dinnerbone")));
        if (n==1003) data(e,"SHARED_FLAGS_ID",(byte)1);
        if (n==1004) data(e,"SHARED_FLAGS_ID",(byte)64);
        if (n==1005) data(e,"SHARED_FLAGS_ID",(byte)32);
        if (n==1006) {
            data(e,"POSE",Pose.SLEEPING);
            packet(new ClientboundAnimatePacket(e,ClientboundAnimatePacket.WAKE_UP));
        }
        if (n==1007) { spawn("horse",11,0); seat(11,19); }
        if (n==1008) data(e,"HEALTH_ID",0f);
        if (n==1010) {
            out.write("w\n");
            for (BlockPos p : BlockPos.betweenClosed(0,2,-6,5,8,0)) {
                var water=Blocks.WATER.defaultBlockState();
                world.blocks.put(p.asLong(),water);
                long key=ChunkPos.pack(p.getX()>>4,p.getZ()>>4);
                if (!world.chunks.containsKey(key)) world.chunks.put(key,chunk());
                world.chunks.get(key).getSection(world.getSectionIndex(p.getY())).setBlockState(p.getX()&15,p.getY()&15,p.getZ()&15,water);
            }
        }
        if (n>=1020 && n<1024) {
            var pos=new BlockPos(2,4,-4);
            var bed=Blocks.BED.pick(net.minecraft.world.item.DyeColor.WHITE).defaultBlockState()
                .setValue(net.minecraft.world.level.block.BedBlock.FACING,Direction.values()[2+n-1020])
                .setValue(net.minecraft.world.level.block.BedBlock.OCCUPIED,true)
                .setValue(net.minecraft.world.level.block.BedBlock.PART,net.minecraft.world.level.block.state.properties.BedPart.HEAD);
            world.blocks.put(pos.asLong(),bed);
            out.write("b\t"+Block.getId(bed)+"\n");
            data(e,"POSE",Pose.SLEEPING,"#SLEEPING_POS_ID",Optional.of(pos));
        }
        if (n>=1100 && n<1200) {
            var p=Pose.values()[n-1100];
            data(e,"POSE",p,"SHARED_FLAGS_ID",(byte)(p==Pose.CROUCHING?2:p==Pose.SWIMMING?16:p==Pose.FALL_FLYING?128:0));
        }
        if (n>=1200 && n<1300) {
            var b = new Scoreboard();
            var team=b.addPlayerTeam("live");
            team.setNameTagVisibility(net.minecraft.world.scores.Team.Visibility.values()[n%4]);
            team.setColor(Optional.of(net.minecraft.world.scores.TeamColor.GOLD));
            team.setSeeFriendlyInvisibles(true);
            b.addPlayerToTeam(e.getScoreboardName(),team);
            if (n>=1204) b.addPlayerToTeam("me",team);
            packet(ClientboundSetPlayerTeamPacket.createAddOrModifyPacket(team,true));
            data(e,"CUSTOM_NAME",Optional.of(Component.literal("team")),"CUSTOM_NAME_VISIBLE",true,"SHARED_FLAGS_ID",(byte)(n>=1204?96:64));
        }
        if (n>=1400 && n<1800) {
            int sound=(n-1400)/200;
            var entry=variants(name,sound).get((n-1400)%200).orElseThrow();
            data(e,sound==1?"SOUND_VARIANT_ID":name.equals("painting")?"PAINTING_VARIANT_ID":"VARIANT_ID",entry);
        }
    }
    static void step() throws Exception {
        out.write("t\n");
        ++world.time;
        for (var e : world.entities.values()) if (!e.isPassenger() && !e.isRemoved()) world.tickNonPassenger(e);
    }
    // 같은 번호를 유지하고 값을 되돌려 바뀐 값만 다시 읽는 경로도 검사한다.
    static void change(String name,Entity e,int n,EntityRenderer renderer) throws Exception {
        if (n==1001) data(e,"BABY_ID",false);
        else if (n==1002) data(e,"CUSTOM_NAME",Optional.empty());
        else if (n==1003 || n==1004 || n==1005) data(e,"SHARED_FLAGS_ID",(byte)0);
        else if (n==1007) seat(11);
        else if (n==11 && name.endsWith("item_frame")) {
            sendMap(new net.minecraft.world.level.saveddata.maps.MapId(37));
        }
        else if (n==2000 && name.equals("player")) {
            equip(e,EquipmentSlot.MAINHAND,ItemStack.EMPTY);
            data(e,"LIVING_ENTITY_FLAGS",(byte)0);
        } else if (n==1400) {
            var reg=variants(name,0);
            data(e,name.equals("painting")?"PAINTING_VARIANT_ID":"VARIANT_ID",reg.get(reg.size()-1).orElseThrow());
        } else if (n==1 && (name.equals("player") || name.equals("zombie") || name.equals("pig"))) {
            packet(new ClientboundRotateHeadPacket(e,(byte)random.nextInt(128)));
            packet(new ClientboundMoveEntityPacket.Pos(19,new VecDelta.Linear((short)201,(short)10,(short)-99),false));
            packet(new ClientboundMoveEntityPacket.Rot(19,(byte)31,(byte)3,true));
        } else return;
        step();
        draw(renderer,e,0);
        draw(renderer,e,.625f);
    }
    static int run(String name,int n,List<Integer> scenarios) throws Exception {
        random.setSeed(482331L + name.hashCode()*31L + n);
        world.entities.clear();
        world.blocks.clear();
        world.chunks.clear();
        world.art = name.equals("painting");
        set(wire,"scoreboard",new Scoreboard());
        world.time = 0;
        set(world,"tickingEntities",ticking = new EntityTickList());
        out.write("s\t"+name+"\t"+n+"\n");
        if (name.equals("fishing_bobber")) spawn("player",11,0);
        int arg = switch(name) {
            case "fishing_bobber" -> 11;
            case "falling_block" -> Block.getId(Blocks.SAND.defaultBlockState());
            case "item_frame","glow_item_frame","painting","cushion" -> 3;
            default -> 0;
        };
        Entity e = spawn(name,19,n>=1300 && n<1400?n-1300:arg);
        if(n==0) more(name,e,scenarios);
        if(n>=1000 && n<2000) special(name,e,n);
        EntityRenderer r = renderer(name,e);
        if (name.equals("item") || name.equals("ominous_item_spawner") || name.endsWith("item_frame"))
            data(e,"ITEM",new ItemStack(Items.STICK,name.equals("item")?37:1));
        int mobs = mobCases(name,e,n);
        int objects = objectCases(name,e,n);
        int hands = humanoidCases(name,e,n>=2000?n-1998:0);
        if (n == 1) {
            packet(new ClientboundMoveEntityPacket.PosRot(19,new VecDelta.Linear((short)(random.nextInt(1800)-900),(short)0,(short)700),(byte)26,(byte)-13,true));
        }
        if (n==1 && e instanceof LivingEntity) {
            packet(new ClientboundHurtAnimationPacket(19,23));
            packet(new ClientboundSwingAnimationPacket(19,InteractionHand.MAIN_HAND,SwingAnimation.DEFAULT));
        }
        int count = n==0 ? 1 : n==1 ? 2 : n==1008 ? 7 : n==1000 ? 1+random.nextInt(60) : 1+random.nextInt(3);
        for (int i=0;i<count;++i) step();
        if (e.isRemoved()) throw new IllegalStateException(name+" removed");
        for (float partial : new float[]{0,.375f,.875f}) draw(r,e,partial);
        change(name,e,n,r);
        return Math.max(mobs,objects)*10000+hands;
    }
    public static void main(String[] args) throws Exception {
        try (var file = Files.newBufferedWriter(Path.of(args[0]))) {
            out = file;
            debug = args.length > 1;
            if (debug) raw = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(Path.of("build/live/live.raw"))));
            prepare();
            for (String name : types.keySet()) {
                ArrayList<Integer> scenarios = new ArrayList<>(List.of(0,1));
                for(int j=0; j<scenarios.size(); ++j) try {
                    int extra = run(name,scenarios.get(j),scenarios);
                    if (j==0) {
                        for (int i=0;i<extra/10000;i++) scenarios.add(i+2);
                        for (int i=0;i<extra%10000;i++) scenarios.add(i+2000);
                    }
                } catch (Throwable t) {
                    System.err.println("실패 "+name+" "+scenarios.get(j)+" "+t);
                    if (failures.size()<3 || debug) t.printStackTrace();
                    failures.add(t);
                }
            }
            if (debug) raw.close();
            out.write("end\t"+types.size()+"\t"+cases+"\t"+packets+"\t"+draws+"\t"+vertices+"\t"+failures.size()+"\n");
        }
        System.out.printf("종류 %d, 상태 %d, 패킷 %d, 제출 %d, 정점 %d, 실패 %d%n",types.size(),cases,packets,draws,vertices,failures.size());
        System.exit(failures.isEmpty()?0:1);
    }
}
