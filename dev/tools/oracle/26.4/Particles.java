import com.mojang.blaze3d.platform.Transparency;
import com.mojang.blaze3d.vertex.*;
import com.mojang.renderpearl.api.pipeline.PrimitiveTopology;
import it.unimi.dsi.fastutil.ints.IntList;
import java.io.*;
import java.lang.classfile.*;
import java.lang.classfile.instruction.InvokeInstruction;
import java.lang.constant.*;
import java.lang.invoke.MethodHandles;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import net.minecraft.SharedConstants;
import net.minecraft.client.Camera;
import net.minecraft.client.Minecraft;
import net.minecraft.client.color.block.BlockColors;
import net.minecraft.client.model.geom.EntityModelSet;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.particle.*;
import net.minecraft.client.renderer.LevelEventHandler;
import net.minecraft.client.renderer.block.BlockStateModelSet;
import net.minecraft.client.renderer.culling.Frustum;
import net.minecraft.client.renderer.item.ItemModelResolver;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.client.renderer.state.level.*;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.model.ModelManager;
import net.minecraft.client.resources.model.sprite.Material;
import net.minecraft.core.BlockPos;
import net.minecraft.core.RegistryAccess;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.particles.*;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.sounds.SoundEvent;
import net.minecraft.sounds.SoundSource;
import net.minecraft.tags.FluidTags;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.GsonHelper;
import net.minecraft.util.RandomSource;
import net.minecraft.world.entity.Entity;
import net.minecraft.world.entity.EntityEvent;
import net.minecraft.world.entity.EntityTypes;
import net.minecraft.world.entity.ItemOwner;
import net.minecraft.world.entity.npc.villager.Villager;
import net.minecraft.world.entity.player.Player;
import net.minecraft.world.item.ItemDisplayContext;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import net.minecraft.world.item.component.FireworkExplosion;
import net.minecraft.world.level.BlockGetter;
import net.minecraft.world.level.EmptyBlockGetter;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.block.state.properties.BlockStateProperties;
import net.minecraft.world.level.block.state.properties.SculkSensorPhase;
import net.minecraft.world.level.gameevent.BlockPositionSource;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.phys.Vec3;
import org.joml.Matrix4f;
import org.joml.Quaternionf;

// dev/tools/oracle.sh Particles build/particles/oracle.tsv data/particles.tsv
public class Particles {
    // 입자의 필드 초기화가 생성자 계산보다 먼저이므로, 화면 없이 돌릴 때만 시드 없는 호출을 시드 있는 호출로 바꾼다.
    static void seedConstructor() throws Exception {
        var anchor = SpriteSet.class;
        var lookup = MethodHandles.privateLookupIn(anchor, MethodHandles.lookup());
        var cf = ClassFile.of();
        var random = ClassDesc.of("net.minecraft.util.RandomSource");
        try (var bytes = anchor.getResourceAsStream("Particle.class")) {
            var code = cf.transformClass(cf.parse(bytes.readAllBytes()), ClassTransform.transformingMethodBodies((b, ins) -> {
                if (ins instanceof InvokeInstruction i && i.owner().asSymbol().equals(random) && i.name().equalsString("create")
                        && i.typeSymbol().parameterCount() == 0) {
                    b.ldc("particles.seed")
                     .invokestatic(ClassDesc.of("java.lang.System"), "getProperty", MethodTypeDesc.of(ConstantDescs.CD_String, ConstantDescs.CD_String))
                     .invokestatic(ConstantDescs.CD_Long, "parseLong", MethodTypeDesc.of(ConstantDescs.CD_long, ConstantDescs.CD_String))
                     .invokestatic(random, "create", MethodTypeDesc.of(random, ConstantDescs.CD_long), true);
                } else b.with(ins);
            }));
            lookup.defineClass(code);
        }
    }
    public static void main(String[] args) throws Exception {
        seedConstructor();
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var registries = VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(DataComponentInitializers.PendingComponents::apply);
        var packs = ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        try (var resources = new MultiPackResourceManager(PackType.SERVER_DATA, packs.openAllSelected())) {
            var tagged = new RegistryAccess.ImmutableRegistryAccess(List.of(BuiltInRegistries.FLUID, BuiltInRegistries.BLOCK));  // 블록은 고드름(SPELEOTHEMS)이 쓴다
            TagLoader.loadTagsForExistingRegistries(resources, tagged).forEach(tags -> tags.apply());
        }
        Stubs.fill();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        if (!Blocks.WATER.defaultBlockState().getFluidState().is(FluidTags.WATER)) throw new AssertionError("물 태그 누락");
        Probe.run(Path.of(args[0]), Path.of(args[1]));
    }

    @SuppressWarnings("deprecation")
    static final class Probe {
        static final Map<String, Field> fields = new HashMap<>();
        static Field field(Class<?> cls, String key) throws Exception {
            var id = cls.getName() + "." + key;
            var f = fields.get(id);
            if (f == null) {
                f = cls.getDeclaredField(key);
                f.setAccessible(true);
                fields.put(id, f);
            }
            return f;
        }
        static void put(Object target, String key, Object value) throws Exception {
            field(target.getClass(), key).set(target, value);
        }
        static <T> T empty(Class<T> type) throws Exception {
            var u = Class.forName("sun.misc.Unsafe");
            return type.cast(u.getMethod("allocateInstance", Class.class).invoke(field(u, "theUnsafe").get(null), type));
        }

        static TextureAtlasSprite sprite(Identifier atlas, int i) throws Exception {
            var sprite = empty(TextureAtlasSprite.class);
            var contents = empty(SpriteContents.class);
            put(contents, "transparency", Transparency.NONE);
            put(sprite, "contents", contents);
            put(sprite, "atlasLocation", atlas);
            put(sprite, "u0", i / 64f); put(sprite, "u1", (i + 1) / 64f);
            put(sprite, "v0", .25f); put(sprite, "v1", .5f);
            return sprite;
        }

        static void setup(Minecraft mc) throws Exception {
            field(Minecraft.class, "instance").set(null, mc);
            put(mc, "blockColors", BlockColors.createDefault());
            var manager = empty(ModelManager.class);
            put(mc, "modelManager", manager);
            put(manager, "entityModelSet", EntityModelSet.vanilla());
            var stone = new Material.Baked(sprite(TextureAtlas.LOCATION_BLOCKS, 0), false);
            var apple = new Material.Baked(sprite(TextureAtlas.LOCATION_ITEMS, 0), false);
            put(manager, "blockStateModelSet", new BlockStateModelSet(Map.of(), null) {
                @Override public Material.Baked getParticleMaterial(BlockState state) { return stone; }
            });
            put(mc, "itemModelResolver", new ItemModelResolver(manager) {
                @Override public void appendItemLayers(ItemStackRenderState out, ItemStack stack, ItemDisplayContext ctx,
                        Level level, ItemOwner owner, int seed) { out.newLayer().setParticleMaterial(apple); }
            });
        }

        static PrintWriter out;
        static void row(PrintWriter writer, Object... values) {
            var b = new StringBuilder();
            for (Object v : values) {
                if (b.length() > 0) b.append('\t');
                if (v instanceof Boolean flag) b.append(flag ? 1 : 0);
                else b.append(v);
            }
            writer.print(b.append('\n'));
        }

        static String name(ParticleType<?> type) { return BuiltInRegistries.PARTICLE_TYPE.getKey(type).getPath(); }

        // 바닥 아래는 돌, W일 때만 수면을 둔다. 자식 요청은 다시 생성하기 전에 비교한다.
        static final BlockPos POS = new BlockPos(1,5,-3);
        static class Floor extends ClientLevel {
            boolean water, seeded;
            BlockState sample;
            Floor() { super(null, null, null, null, 0, 0, null, 0); }
            @Override public boolean isClientSide() { return true; }
            @Override public int getMinY() { return -64; }
            @Override public int getHeight() { return 384; }
            @Override public BlockGetter getChunkForCollisions(int x, int z) { return this; }
            @Override public boolean hasChunk(int x, int z) { return false; }
            @Override public boolean isRainingAt(BlockPos pos) { return false; }
            @Override public BlockState getBlockState(BlockPos p) {
                if (sample != null && POS.equals(p)) return sample;
                if (water && p.getY() >= 1 && p.getY() <= 5) return Blocks.WATER.defaultBlockState();
                return (p.getY() < 0 ? Blocks.STONE : Blocks.AIR).defaultBlockState();
            }
            @Override public FluidState getFluidState(BlockPos p) { return getBlockState(p).getFluidState(); }
            @Override public Player getNearestPlayer(double x, double y, double z, double range, boolean spectator) { return null; }
            @Override public void addParticle(ParticleOptions p, double x, double y, double z, double xd, double yd, double zd) {
                row(out, "A", name(p.getType()), x, y, z, xd, yd, zd);
            }
            @Override public void addAlwaysVisibleParticle(ParticleOptions p, double x, double y, double z, double xd, double yd, double zd) {
                addParticle(p, x, y, z, xd, yd, zd);
            }
            @Override public void playLocalSound(double x, double y, double z, SoundEvent event, SoundSource src, float vol, float pitch, boolean delay) {
                if (seeded) row(out,"H",event.location(),x,y,z,vol,pitch,delay,getRandom().nextLong());
            }
        }

        @SuppressWarnings({"rawtypes", "unchecked"})
        static ParticleOptions options(ParticleType type) {
            if (type instanceof SimpleParticleType simple) return simple;
            int color = 0x9a53b7ed, rgb = color & 0xffffff;
            return switch (name(type)) {
                case "block", "block_marker", "dust_pillar", "block_crumble", "falling_dust" ->
                    new BlockParticleOption(type, Blocks.STONE.defaultBlockState());
                case "dust" -> new DustParticleOptions(rgb, 1.5f);
                case "dust_color_transition" -> new DustColorTransitionOptions(rgb, 0xe26144, 1.5f);
                case "entity_effect", "tinted_leaves", "flash" -> ColorParticleOption.create(type, color);
                case "dragon_breath" -> PowerParticleOption.create(type, 1.25f);
                case "effect", "instant_effect" -> SpellParticleOption.create(type, rgb, 1.25f);
                case "geyser", "geyser_plume" -> new GeyserParticleOptions(type, 2);
                case "geyser_base", "geyser_poof" -> new GeyserBaseParticleOptions(type, 2, 1.25f);
                case "item" -> new ItemParticleOption(type, Items.APPLE);
                case "bubble_column_up" -> BubbleColumnUpParticleOptions.HALF_POP;  // 터질 확률 0.5
                case "current_down" -> WaterCurrentDownParticleOptions.DEFAULT;  // 반지름 0.5
                case "sculk_charge" -> new SculkChargeParticleOptions(.375f);
                case "shriek" -> new ShriekParticleOption(7);
                case "trail" -> new TrailParticleOption(new Vec3(4.5,3.5,-1.5), rgb, 7);
                case "vibration" -> new VibrationParticleOption(new BlockPositionSource(new BlockPos(4,3,-2)), 7);
                default -> throw new IllegalArgumentException(name(type));
            };
        }

        static String candles(AbstractCandleBlock b) throws Exception {
            var offsets = AbstractCandleBlock.class.getDeclaredMethod("getParticleOffsets", BlockState.class);
            offsets.setAccessible(true);
            var variants = new StringJoiner(";", "/", "");
            var lit = b.defaultBlockState().setValue(AbstractCandleBlock.LIT, true);
            for (var count : b instanceof CandleBlock ? CandleBlock.CANDLES.getPossibleValues() : List.of(1)) {
                var state = b instanceof CandleBlock ? lit.setValue(CandleBlock.CANDLES, count) : lit;
                var points = new StringJoiner(",");
                for (var point : (Iterable<?>)offsets.invoke(b, state)) {
                    var v = (Vec3)point;
                    points.add(v.x + "," + v.y + "," + v.z);
                }
                variants.add(points.toString());
            }
            return variants.toString();
        }

        static void table(ParticleResources resources, PrintWriter data) throws Exception {
            var sets = new HashMap<Identifier, Object>();
            ((Map<?,?>)field(ParticleResources.class,"SPRITE_SETS").get(null)).forEach((key, set) -> sets.put(((net.minecraft.resources.ResourceKey<?>)key).identifier(), set));
            var providers = (Map<?,?>)field(ParticleResources.class,"providers").get(resources);
            var registry = BuiltInRegistries.PARTICLE_TYPE;
            for (var type : registry) {
                var set = sets.get(registry.getKey(type));
                var provider = providers.get(type);
                var sprites = new ArrayList<TextureAtlasSprite>();
                if (set != null) {
                    var path = Path.of("dev/ref/vanilla/assets/minecraft/particles/" + name(type) + ".json");
                    try (var reader = Files.newBufferedReader(path)) {
                        var ids = ParticleDescription.fromJson(GsonHelper.parse(reader)).getTextures();
                        for (int i = 0; i < Math.max(1, ids.size()); i++) sprites.add(sprite(TextureAtlas.LOCATION_PARTICLES, i));
                    }
                    put(set, "sprites", sprites);
                }
                row(data, name(type), type.getOverrideLimiter(), provider == null ? "-" :
                    provider.getClass().getName().replace("net.minecraft.client.particle.", ""), set != null, sprites.size());
            }
            for (var cls : List.of(LevelEvent.class, EntityEvent.class))
                for (var f : cls.getFields())
                    if (Modifier.isStatic(f.getModifiers()) && Modifier.isFinal(f.getModifiers()) && (f.getType()==int.class || f.getType()==byte.class))
                        row(data, cls == LevelEvent.class ? "@level" : "@entity", f.getInt(null), f.getName());
            for (var b : BuiltInRegistries.BLOCK) {
                var key = BuiltInRegistries.BLOCK.getKey(b);
                var state = b.defaultBlockState();
                int dust = b instanceof FallingBlock falling ? falling.getDustColor(state, EmptyBlockGetter.INSTANCE, BlockPos.ZERO)
                    : state.getMapColor(EmptyBlockGetter.INSTANCE, BlockPos.ZERO).col;
                row(data, "@dust", key, dust & 0xffffff);
                var cls = b.getClass().getMethod("animateTick", BlockState.class, Level.class, BlockPos.class, RandomSource.class).getDeclaringClass();
                String suffix = "";
                if (b instanceof FallingParticlesLeavesBlock) {
                    var leaf = b instanceof UntintedParticleLeavesBlock ?
                        (ParticleOptions)field(UntintedParticleLeavesBlock.class, "leafParticle").get(b) : null;
                    suffix = "/" + field(FallingParticlesLeavesBlock.class, "leafParticleChance").getFloat(b)
                        + "/" + name(leaf == null ? ParticleTypes.TINTED_LEAVES : leaf.getType());
                } else if (b instanceof TorchBlock)
                    suffix = "/" + name((ParticleType<?>)field(TorchBlock.class, "flameParticle").get(b));
                else if (b instanceof AbstractCandleBlock candle) suffix = candles(candle);
                if (cls != Block.class) row(data, "@block", key, cls.getSimpleName() + suffix);
                if (b instanceof BonemealableBlock grow)
                    row(data, "@growth", key, (grow.getType() == BonemealableBlock.Type.NEIGHBOR_SPREADER ? 10 : 0) + grow.getParticlePos(BlockPos.ZERO).getY());
            }
            for (var shape : List.of("STAR", "CREEPER")) {
                var xy = (double[][])field(FireworkParticles.Starter.class,shape + "_PARTICLE_COORDS").get(null);
                for (var pair : xy) row(data, "@" + shape.toLowerCase(Locale.ROOT), pair[0], pair[1]);
            }
            row(data, "@black", FireworkExplosion.DEFAULT_COLOR_TINTS.black());
        }

        static Object get(Particle p, String name) throws Exception { return field(Particle.class, name).get(p); }
        static float quad(Particle p, String name) throws Exception {
            return p instanceof SingleQuadParticle ? field(SingleQuadParticle.class, name).getFloat(p) : 0;
        }
        static int states, vertices;
        static void state(Particle p, int tick) throws Exception {
            row(out, "S", tick, get(p,"age"), get(p,"lifetime"), get(p,"x"), get(p,"y"), get(p,"z"), get(p,"xd"), get(p,"yd"), get(p,"zd"),
                quad(p,"rCol"), quad(p,"gCol"), quad(p,"bCol"), quad(p,"alpha"), quad(p,"quadSize"), quad(p,"roll"), quad(p,"oRoll"),
                get(p,"gravity"), get(p,"friction"), get(p,"onGround"), get(p,"hasPhysics"));
            states++;
        }

        static final ParticlesRenderState extracted = new ParticlesRenderState();
        static final Frustum all = new Frustum(new Matrix4f(), new Matrix4f()) {
            @Override public boolean pointInFrustum(double x, double y, double z) { return true; }
        };
        static Camera camera;
        static void render(ParticleEngine engine, float t, ByteBufferBuilder buffer) throws Exception {
            extracted.reset();
            engine.extract(extracted, all, camera, t);
            boolean visible = false;
            for (var group : extracted.particles) {
                if (!(group instanceof QuadParticleRenderState quads) || quads.isEmpty()) continue;
                for (var layer : quads.layers()) {
                    var builder = new BufferBuilder(buffer, PrimitiveTopology.QUADS, DefaultVertexFormat.PARTICLE);
                    quads.buildLayer(layer, builder);
                    try (var mesh = builder.build()) {
                        if (mesh == null) continue;
                        int id = layer.textureAtlasLocation().equals(TextureAtlas.LOCATION_PARTICLES) ? 0 :
                            layer.textureAtlasLocation().equals(TextureAtlas.LOCATION_BLOCKS) ? 2 : 4;
                        var bytes = new byte[mesh.vertexBuffer().remaining()];
                        mesh.vertexBuffer().get(bytes);
                        row(out, "V", t, id + (layer.translucent() ? 1 : 0), HexFormat.of().formatHex(bytes));
                        vertices += bytes.length / DefaultVertexFormat.PARTICLE.getVertexSize();
                        visible = true;
                    }
                }
            }
            if (!visible) row(out,"V",t,-1,"-");
            for (var group : extracted.particles) if (group.getClass().getEnclosingClass() == ElderGuardianParticleGroup.class) {
                for (var guardian : (List<?>)field(group.getClass(),"states").get(group)) {
                    var pose = (PoseStack)field(guardian.getClass(),"poseStack").get(guardian);
                    var color = field(guardian.getClass(),"color").getInt(guardian);
                    var values = new ArrayList<Object>(List.of("G",t,color));
                    for (float f : pose.last().pose().get(new float[16])) values.add(f);
                    row(out,values.toArray());
                }
            }
        }

        // JIT 단계가 달라지면 마지막 틱의 NaN 부호가 달라질 수 있어 기록 전에 같은 정점 쓰기를 반복한다.
        static void warmup(ParticleEngine engine, ByteBufferBuilder buffer) {
            System.setProperty("particles.seed","23456");
            engine.getRandom().setSeed(12345);
            for (int round=0; round<24; round++) {
                engine.clearParticles();
                var signal = engine.createParticle(options(ParticleTypes.VIBRATION),1.25,1.5,-2.75,.125,.0625,-.1875);
                while (signal.isAlive()) {
                    engine.tick();
                    if (!signal.isAlive()) break;
                    for (int frame=0; frame<160; frame++) {
                        extracted.reset();
                        engine.extract(extracted,all,camera,frame/160f);
                        for (var group : extracted.particles) if (group instanceof QuadParticleRenderState quads)
                            for (var layer : quads.layers()) {
                                var builder = new BufferBuilder(buffer,PrimitiveTopology.QUADS,DefaultVertexFormat.PARTICLE);
                                quads.buildLayer(layer,builder);
                                builder.buildOrThrow().close();
                            }
                    }
                }
            }
            extracted.reset();
            engine.clearParticles();
        }

        static void scenario(ParticleType<?> type, ParticleEngine engine, Floor level, ByteBufferBuilder buffer, int offset, double dx, double dy, double dz) throws Exception {
            int e = 12345 + offset, p = 23456 + offset, l = 34567 + offset, s = 45678 + offset;
            row(out,level.water ? "W" : "P", name(type),e,p,l,s,1.25,1.5,-2.75,dx,dy,dz);
            engine.clearParticles();
            engine.getRandom().setSeed(e);
            System.setProperty("particles.seed", Integer.toString(p));
            level.getRandom().setSeed(l);
            var spell = (RandomSource)field(SpellParticle.class,"RANDOM").get(null);
            spell.setSeed(s);
            Particle particle = engine.createParticle(options(type), 1.25,1.5,-2.75,dx,dy,dz);
            if (particle == null) row(out, "R");
            else for (int tick = 0; tick < 1024; ++tick) {
                engine.tick();
                if (!particle.isAlive()) break;
                state(particle,tick);
                render(engine,0,buffer);
                render(engine,.375f,buffer);
                render(engine,.875f,buffer);
            }
            row(out,"E",engine.getRandom().nextInt(), particle == null ? 0 : ((RandomSource)get(particle,"random")).nextInt(),
                level.getRandom().nextInt(),spell.nextInt(),particle == null || !particle.isAlive());
        }
        // 불꽃의 모양은 꼬리와 섞이기 전에 Starter가 엔진에 넣은 순서로 읽는다.
        static void fireworks(ParticleEngine engine, Floor level) throws Exception {
            engine.clearParticles();
            engine.getRandom().setSeed(12345);
            System.setProperty("particles.seed", "23456");
            level.getRandom().setSeed(34567);
            var options = new ArrayList<FireworkExplosion>();
            for (var shape : FireworkExplosion.Shape.values()) {
                boolean trail = shape != FireworkExplosion.Shape.BURST;
                options.add(new FireworkExplosion(shape, trail ? IntList.of(0x53b7ed, 0xe26144) : IntList.of(),
                    trail ? IntList.of(0x100f13) : IntList.of(), trail, trail));
            }
            var starter = new FireworkParticles.Starter(level, 1.25,1.5,-2.75,.125,.0625,-.1875,engine,options,false);
            var adds = (Queue<?>)field(ParticleEngine.class,"particlesToAdd").get(engine);
            for (int tick = 0; starter.isAlive(); tick++) {
                starter.tick();
                for (var a : adds) if (a instanceof SimpleAnimatedParticle spark)
                    row(out,"F",tick,get(spark,"xd"),get(spark,"yd"),get(spark,"zd"),quad(spark,"rCol"),quad(spark,"gCol"),quad(spark,"bCol"));
                engine.clearParticles();
            }
        }
        static void entities(ParticleEngine engine, Floor level) throws Exception {
            var villager = empty(Villager.class);
            var random = RandomSource.create(0);
            var start = new Vec3(1.25, 5.5, -2.75);
            var motion = new Vec3(.125, .0625, -.1875);
            field(Entity.class,"level").set(villager,level);
            field(Entity.class,"random").set(villager,random);
            field(Entity.class,"dimensions").set(villager,EntityTypes.VILLAGER.getDimensions());
            field(Entity.class,"eyeHeight").set(villager,EntityTypes.VILLAGER.getDimensions().eyeHeight());  // 26.4 는 숨 막힌 거품을 눈높이에서 낸다
            field(Entity.class,"deltaMovement").set(villager,motion);
            villager.xo = 3;
            villager.yo = 6;
            villager.zo = -2;
            for (int seed : new int[]{1, 12345, 45678}) for (int id : new int[]{12,13,14,42,46,53,60,67,-1}) {
                random.setSeed(seed);
                level.getRandom().setSeed(seed+321);
                field(Entity.class,"position").set(villager,start);
                row(out,"T",id,seed,seed+321,villager.getBbWidth(),villager.getBbHeight());
                if (id >= 0) villager.handleEntityEvent((byte)id);
                else {
                    // 추적 입자는 생성자에서 한 번, 그 뒤에는 움직인 위치에서 두 번 나온다.
                    engine.clearParticles();
                    System.setProperty("particles.seed", Integer.toString(seed));
                    engine.createTrackingEmitter(villager,ParticleTypes.CRIT);
                    for (int t=1; t<=3; ++t) {
                        field(Entity.class,"position").set(villager,start.add(motion.scale(t)));
                        engine.tick();
                    }
                }
                row(out,"D",random.nextInt(),level.getRandom().nextInt());
            }
        }
        static void events(Minecraft mc, Floor level) {
            var states = new ArrayList<BlockState>();
            for (var block : List.of(Blocks.TORCH, Blocks.WALL_TORCH, Blocks.SOUL_TORCH, Blocks.COPPER_WALL_TORCH,
                    Blocks.REDSTONE_TORCH, Blocks.REDSTONE_WALL_TORCH, Blocks.CAMPFIRE, Blocks.SPORE_BLOSSOM, Blocks.BREWING_STAND,
                    Blocks.NETHER_PORTAL, Blocks.ENDER_CHEST, Blocks.END_ROD, Blocks.END_PORTAL, Blocks.WET_SPONGE,
                    Blocks.CRYING_OBSIDIAN, Blocks.GRAVEL, Blocks.DRIED_GHAST, Blocks.MYCELIUM, Blocks.ENCHANTING_TABLE,
                    Blocks.FIRE, Blocks.SOUL_FIRE, Blocks.SAND, Blocks.PALE_HANGING_MOSS, Blocks.SHORT_DRY_GRASS,
                    Blocks.DEAD_BUSH, Blocks.CHERRY_LEAVES))
                states.add(block.defaultBlockState());
            states.add(Blocks.RESPAWN_ANCHOR.defaultBlockState().setValue(RespawnAnchorBlock.CHARGE, 3));
            states.add(Blocks.REDSTONE_WIRE.defaultBlockState().setValue(BlockStateProperties.POWER, 15));
            states.add(Blocks.SCULK_SENSOR.defaultBlockState().setValue(SculkSensorBlock.PHASE, SculkSensorPhase.ACTIVE));
            for (var block : List.of(Blocks.LEVER, Blocks.REPEATER))
                states.add(block.defaultBlockState().setValue(BlockStateProperties.POWERED, true));
            for (var block : List.of(Blocks.FURNACE, Blocks.BLAST_FURNACE, Blocks.SMOKER, Blocks.REDSTONE_ORE, Blocks.CANDLE_CAKE))
                states.add(block.defaultBlockState().setValue(BlockStateProperties.LIT, true));
            for (var count : CandleBlock.CANDLES.getPossibleValues())
                states.add(Blocks.CANDLE.defaultBlockState().setValue(CandleBlock.LIT, true).setValue(CandleBlock.CANDLES, count));
            for (var state : states) for (int seed : new int[]{1, 3, 19, 35, 12345, 45678, 4608}) {
                level.sample = state;
                var animation = RandomSource.create(seed);
                level.getRandom().setSeed(seed + 321);
                row(out,level.seeded ? "C" : "B",Block.getId(state),seed,seed+321);
                state.getBlock().animateTick(state,level,POS,animation);
                row(out,"D",animation.nextInt(),level.getRandom().nextInt());
            }
            // 26.4 에 새로 생긴 것. 고드름은 0.02 의 확률로만 눈가루를 떨구므로 걸리는 씨앗을 찾아 넣는다
            int drip = 0;
            while (RandomSource.create(drip).nextFloat() > .02f) drip++;
            var icicle = Blocks.ICICLE.defaultBlockState().setValue(BlockStateProperties.VERTICAL_DIRECTION, net.minecraft.core.Direction.DOWN);
            for (var state : List.of(Blocks.ICE.defaultBlockState(), Blocks.FROSTED_ICE.defaultBlockState(), Blocks.BRITTLE_ICE.defaultBlockState(), Blocks.ICE_CRYSTAL.defaultBlockState(), icicle))
                for (int seed : new int[]{1, 12345, drip}) {
                    level.sample = state;
                    var animation = RandomSource.create(seed);
                    level.getRandom().setSeed(seed + 321);
                    row(out,level.seeded ? "C" : "B",Block.getId(state),seed,seed+321);
                    state.getBlock().animateTick(state,level,POS,animation);
                    row(out,"D",animation.nextInt(),level.getRandom().nextInt());
                }
            level.sample = null;
            var handler = new LevelEventHandler(mc, level);
            for (var test : new int[][]{
                {1501,0},{1502,0},{1503,0},{2000,2},{2004,0},{2006,1},{2008,0},{2009,0},{2010,5},{2011,6},{2012,9},
                {2015,125},{2016,140},{2017,123456},{2018,2456},{3002,1},{3002,-1},{3003,0},{3004,0},{3005,0},
                {3006,0},{3006,197},{3007,0},{3009,0},{3011,0},{3012,1},{3013,3},{3014,0},{3017,0},{3018,0},
                {3019,2},{3020,1},{3021,0}
            }) {
                int seed = 34567 + test[0];
                level.getRandom().setSeed(seed);
                row(out,level.seeded ? "M" : "L",test[0],test[1],0,seed);
                handler.levelEvent(test[0],POS,test[1]);
                row(out,"D",RandomSource.create(0).nextInt(),level.getRandom().nextInt());
            }
        }
        static void run(Path oracle, Path data) throws Exception {
            Files.createDirectories(oracle.toAbsolutePath().getParent());
            var resources = new ParticleResources();
            var names = new StringWriter();
            try (var writer = new PrintWriter(names)) {
                table(resources, writer);
            }
            var mc = empty(Minecraft.class);
            setup(mc);
            var level = empty(Floor.class);
            field(Level.class,"random").set(level,RandomSource.create(0));
            var engine = new ParticleEngine(level,resources);
            put(mc,"particleEngine",engine);
            camera = empty(Camera.class);
            put(camera,"position",new Vec3(0,2,3));
            put(camera,"rotation",new Quaternionf().rotationYXZ((float)Math.PI-17*(float)(Math.PI/180), 11*(float)(Math.PI/180), 0));
            int errors = 0, types = 0;
            var records = new StringWriter();
            try (var writer = new PrintWriter(records); var buffer = new ByteBufferBuilder(4096)) {
                out = writer;
                warmup(engine,buffer);
                for (var type : BuiltInRegistries.PARTICLE_TYPE) {
                    types++;
                    try {
                        scenario(type,engine,level,buffer,0,.125,.0625,-.1875);
                        scenario(type,engine,level,buffer,1729,0,-.125,0);
                        scenario(type,engine,level,buffer,32134,-.25,-.625,.0625);
                    } catch (Throwable ex) {
                        row(out,"X",name(type),ex);
                        if (++errors < 6) ex.printStackTrace();
                    }
                }
                level.water = true;
                for (var type : List.of(ParticleTypes.BUBBLE,ParticleTypes.BUBBLE_COLUMN_UP,ParticleTypes.CURRENT_DOWN,ParticleTypes.SULFUR_BUBBLES))
                    scenario(type,engine,level,buffer,567,.125,.0625,-.1875);
                level.water = false;
                fireworks(engine,level);
                events(mc,level);
                level.seeded = true;
                events(mc,level);
                entities(engine,level);
            }
            System.out.println(types+" types, "+states+" states, "+vertices+" vertices, "+errors+" errors");
            if (errors > 0) throw new AssertionError(errors);
            // 중간 예외가 나면 먼저 뽑은 검증 자료를 유지한다.
            Files.writeString(data,names.toString());
            Files.writeString(oracle,records.toString());
        }
    }
}
