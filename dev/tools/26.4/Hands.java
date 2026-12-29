import com.google.gson.JsonParser;
import com.mojang.blaze3d.platform.Lighting;
import com.mojang.blaze3d.platform.Transparency;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.blaze3d.vertex.*;
import com.mojang.renderpearl.api.buffers.GpuBufferSlice;
import com.mojang.renderpearl.api.device.*;
import com.mojang.serialization.JsonOps;
import java.io.*;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import java.util.function.Consumer;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.model.Model;
import net.minecraft.client.model.geom.*;
import net.minecraft.client.model.geom.builders.UVPair;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.player.FirstPersonHandsAndItems;
import net.minecraft.client.player.ItemActivation;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.culling.Frustum;
import net.minecraft.client.renderer.extract.LevelExtractor;
import net.minecraft.client.renderer.entity.*;
import net.minecraft.client.renderer.entity.player.AvatarRenderer;
import net.minecraft.client.renderer.entity.state.AvatarRenderState;
import net.minecraft.client.renderer.feature.ItemFeatureRenderer;
import net.minecraft.client.renderer.item.*;
import net.minecraft.client.renderer.rendertype.*;
import net.minecraft.client.renderer.state.GameRenderState;
import net.minecraft.client.renderer.state.MapRenderState;
import net.minecraft.client.renderer.state.level.*;
import net.minecraft.client.renderer.texture.TextureAtlasSprite;
import net.minecraft.client.resources.model.ModelManager;
import net.minecraft.client.resources.model.cuboid.ItemTransform;
import net.minecraft.client.resources.model.geometry.BakedQuad;
import net.minecraft.client.resources.model.geometry.ItemQuads;
import net.minecraft.client.resources.model.sprite.Material;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.Registry;
import net.minecraft.core.RegistryAccess;
import net.minecraft.core.component.*;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.ARGB;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.player.PlayerModelType;
import net.minecraft.world.item.*;
import net.minecraft.world.item.Items;
import net.minecraft.world.item.component.ChargedProjectiles;
import net.minecraft.world.item.component.SwingAnimation;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.chunk.LevelChunk;
import net.minecraft.world.level.chunk.LevelChunkSection;
import net.minecraft.world.level.chunk.PalettedContainer;
import net.minecraft.world.level.chunk.Strategy;
import net.minecraft.world.level.material.FogType;
import net.minecraft.world.level.saveddata.maps.MapId;
import net.minecraft.world.phys.Vec3;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.lwjgl.system.MemoryUtil;

// dev/tools/oracle.sh Hands build/hands/hands.tsv
@SuppressWarnings({"rawtypes","unchecked"})
public class Hands implements InvocationHandler {
    static BufferedWriter out;
    static int cases, draws, vertices;
    interface Pending { void emit() throws Exception; }
    static final List<Pending> pending = new ArrayList<>();
    static Minecraft mc;
    static GameRenderer game;
    static Player player;
    static Lens lens;
    static AvatarRenderer wide, slim;
    static ModelPart probe;
    static ItemQuads quads;
    static ItemPass pass;
    static CpuBuffer buffer;
    static SubmitNodeCollector collector;
    static FirstPersonHandsAndItemsRenderer renderer;
    static final Map<Identifier,ClientItem.Properties> properties = new HashMap<>();

    // 창·GPU가 필요한 객체는 검사 경로에서 읽는 필드만 채운다.
    static Field field(Object o, String name) throws Exception {
        for (Class<?> c = o instanceof Class<?> k ? k : o.getClass(); c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {}
        }
        throw new NoSuchFieldException(name);
    }
    static Object get(Object o, String name) throws Exception {
        return field(o, name).get(o instanceof Class<?> ? null : o);
    }
    static void set(Object o, String name, Object value) throws Exception {
        field(o, name).set(o instanceof Class<?> ? null : o, value);
    }
    static <T> T blank(Class<T> cls) throws Exception {
        Class<?> u = Class.forName("sun.misc.Unsafe");
        return cls.cast(u.getMethod("allocateInstance", Class.class).invoke(get(u, "theUnsafe"), cls));
    }

    static class Player extends LocalPlayer {
        Player() { super(null, null, null, null, null, null, false, null, null); }
        ItemStack main, off;
        int use, remaining;
        boolean busy, dead, left;
        float swap, pitch, yaw;
        SwingDescription swing;
        @Override public ItemStack getMainHandItem() { return main; }
        @Override public ItemStack getOffhandItem() { return off; }
        @Override public boolean isHandsBusy() { return busy; }
        @Override public boolean isUsingItem() { return use >= 0; }
        @Override public InteractionHand getUsedItemHand() { return hand(use); }
        @Override public ItemStack getUseItem() { return use < 0 ? ItemStack.EMPTY : use == 0 ? main : off; }
        @Override public int getUseItemRemainingTicks() { return remaining; }
        @Override public boolean isDeadOrDying() { return dead; }
        @Override public float getItemSwapScale(float partial) { return swap; }
        @Override public float getViewXRot(float partial) { return pitch; }
        @Override public float getViewYRot(float partial) { return yaw; }
        @Override public HumanoidArm getMainArm() { return left ? HumanoidArm.LEFT : HumanoidArm.RIGHT; }
        @Override public SwingDescription getCurrentSwing() { return swing; }
    }
    static class Lens extends Camera {
        FogType fluid;
        @Override public FogType getFogType() { return fluid; }
        Matrix4f view() {
            setRotation(player.yaw, player.pitch);
            return getViewRotationMatrix(new Matrix4f());
        }
    }
    static class ProbeLevel extends ClientLevel {
        ProbeLevel() { super(null,null,null,null,0,0,null,0); }
        // 26.4 는 칸을 하나씩 묻지 않고 청크의 구역을 훑는다 (LevelReader.findBlocksIn -> BlockScanUtils)
        LevelChunk chunk;
        LevelChunkSection section;
        void start() throws Exception {
            section = blank(LevelChunkSection.class);
            set(section, "states", new PalettedContainer<>(Blocks.AIR.defaultBlockState(), Strategy.createForBlockStates(Block.BLOCK_STATE_REGISTRY)));
            chunk = blank(LevelChunk.class);
            set(chunk, "sections", new LevelChunkSection[]{section});
            set(chunk, "levelHeightAccessor", this);
        }
        @Override public int getMinY() { return 0; }
        @Override public int getHeight() { return 16; }
        @Override public LevelChunk getChunk(int x, int z) {
            if (x != 0 || z != 0) throw new AssertionError(x + "," + z);
            return chunk;
        }
        @Override public BlockState getBlockState(BlockPos pos) { return section.getBlockState(pos.getX(), pos.getY(), pos.getZ()); }
    }
    // renderLevel의 실제 행렬을 GPU 전송 직전에 회수한다.
    static class Capture extends RuntimeException {
        final Matrix4f matrix;
        Capture(Matrix4f matrix) { this.matrix = matrix; }
    }
    static class ProjectionSink extends ProjectionMatrixBuffer {
        ProjectionSink() { super(""); }
        @Override public GpuBufferSlice getBuffer(Matrix4f matrix) { throw new Capture(matrix); }
    }
    static class Light extends Lighting {
        boolean items;
        @Override public void setupFor(Entry entry) {
            if (entry != Entry.ITEMS_3D) throw new AssertionError(entry);
            items = true;
        }
    }
    // 텍스처 바인딩과 업로드만 건너뛰고 실제 아이템 피처가 쓴 바이트를 받는다.
    static class CpuBuffer extends StagedVertexBuffer {
        CpuBuffer() { super(() -> "", 0); }
        VertexConsumer target;
        @Override public VertexConsumer getVertexBuilder(Draw draw) { return target; }
    }
    static class ItemPass extends ItemFeatureRenderer {
        void prepare(Submit submit, VertexConsumer builder) {
            buffer.target = builder;
            buildGroup(null, List.of(submit));
        }
    }
    static void prepareQuad() throws Exception {
        var sprite = blank(TextureAtlasSprite.class);
        set(sprite, "atlasLocation", Identifier.withDefaultNamespace("textures/atlas/items.png"));
        var material = BakedQuad.MaterialInfo.of(new Material.Baked(sprite, false), Transparency.TRANSPARENT, -1, null, 0);
        var quad = new BakedQuad(new Vector3f(0,0,.25f), new Vector3f(1,0,.25f), new Vector3f(1,1,.25f), new Vector3f(0,1,.25f),
            UVPair.pack(0,0), UVPair.pack(1,0), UVPair.pack(1,1), UVPair.pack(0,1), Direction.SOUTH, material);
        quads = ItemQuads.split(List.of(quad));
        pass = new ItemPass();
        buffer = blank(CpuBuffer.class);
        var group = blank(field(pass, "currentGroup").getType());
        set(group, "stagedBuffer", buffer);
        set(group, "lastDraw", blank(StagedVertexBuffer.Draw.class));
        set(group, "lastRenderType", material.itemRenderType());
        set(pass, "currentGroup", group);
    }

    static void layers() throws Exception {
        var sprite = quads.all().getFirst().materialInfo().sprite();
        // 양손 반전, 비균일 배율, 면의 발광과 특수 반짝임까지 실제 피처에 통과시킨다.
        for (var foil : ItemStackRenderState.FoilType.values()) for (var dir : Direction.values()) for (boolean left : new boolean[]{false,true}) {
            var display = left ? ItemDisplayContext.FIRST_PERSON_LEFT_HAND : ItemDisplayContext.FIRST_PERSON_RIGHT_HAND;
            var transform = new ItemTransform(new Vector3f(12,83,-23),new Vector3f(.25f,-.125f,.5f),new Vector3f(.75f,.5f,1.25f));
            var p = new PoseStack();
            p.translate(.5625f,-.375f,-.75f);
            transform.apply(left,p.last());
            boolean translucent = left == (dir.ordinal() % 2 == 0);
            var material = BakedQuad.MaterialInfo.of(new Material.Baked(sprite,false),
                translucent ? Transparency.TRANSLUCENT : Transparency.TRANSPARENT,0,null,9);
            var quad = new BakedQuad(new Vector3f(0,0,.25f), new Vector3f(1,0,.25f), new Vector3f(1,1,.25f), new Vector3f(0,1,.25f),
                UVPair.pack(0,0), UVPair.pack(1,0), UVPair.pack(1,1), UVPair.pack(0,1),dir,material);
            var item = new ItemFeatureRenderer.Submit(p.last(),display,0xb00030,10 << 16,0,new int[]{0xff32ab7c},List.of(quad),foil);
            var type = switch (foil) {
                case NONE -> material.itemRenderType();
                case STANDARD -> material.itemGlintRenderType();
                case SPECIAL -> material.itemGlintSpecialRenderType();
            };
            set(get(pass,"currentGroup"),"lastRenderType",type);
            write("Q",foil.name(),dir.ordinal(),left,translucent);
            record(type,5,b -> pass.prepare(item,b));
            finish();
        }
    }

    static void setup() throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var lookup = net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(DataComponentInitializers.PendingComponents::apply);
        Stubs.fill();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        mc = blank(Minecraft.class);
        set(Minecraft.class, "instance", mc);
        set(mc, "options", blank(Options.class));
        set(mc.options, "fovEffectScale", blank(OptionInstance.class));
        game = blank(GameRenderer.class);
        set(mc, "gameRenderer", game);
        set(game, "gameRenderState", new GameRenderState());
        set(game, "levelProjectionMatrixBuffer", blank(ProjectionSink.class));
        set(game, "lighting", blank(Light.class));
        set(mc, "mapRenderer", blank(MapRenderer.class));
        var dispatcher = blank(EntityRenderDispatcher.class);
        set(mc, "entityRenderDispatcher", dispatcher);
        var manager = blank(ModelManager.class);
        set(manager, "itemProperties", properties);
        prepareQuad();
        set(mc, "itemModelResolver", new ItemModelResolver(manager) {
            // 아이템 자체는 양쪽 모두 화살 모델로 고정해 손의 자세와 표시 문맥을 검사한다.
            @Override public void appendItemLayers(ItemStackRenderState state, ItemStack stack, ItemDisplayContext context,
                                                    Level level, ItemOwner owner, int seed) {
                state.newLayer().setQuads(quads);
            }
        });
        player = blank(Player.class);
        player.setId(19);
        set(player, "minecraft", mc);
        var level = blank(ClientLevel.class);
        set(level, "mapData", Map.of());
        set(player, "level", level);
        lens = new Lens();
        set(lens, "entity", player);
        var context = new EntityRendererProvider.Context(dispatcher, null, mc.getItemModelResolver(), mc.getMapRenderer(),
            net.minecraft.server.packs.resources.ResourceManager.Empty.INSTANCE, EntityModelSet.vanilla(), null, null, null, null, null);
        wide = new AvatarRenderer(context, false);
        slim = new AvatarRenderer(context, true);
        probe = context.bakeLayer(ModelLayers.ARROW);
        renderer = new FirstPersonHandsAndItemsRenderer(mc);
        collector = (SubmitNodeCollector) Proxy.newProxyInstance(Hands.class.getClassLoader(), new Class[]{SubmitNodeCollector.class}, new Hands());
    }

    static void write(Object... data) throws IOException {
        StringJoiner line = new StringJoiner(" ");
        for (Object value : data) line.add(value instanceof Boolean b ? (b ? "1" : "0") : String.valueOf(value));
        out.write(line.toString());
    }
    static void finish() throws Exception {
        for (Pending submit : pending) submit.emit();
        pending.clear();
        out.write('\n');
        ++cases;
    }
    static void record(RenderType rt, int kind, Consumer<VertexConsumer> render) throws Exception {
        int phase = rt.hasBlending() && (kind != 2 || !rt.forceSolidModelPhase()) ? (kind == 2 ? 2 : kind == 5 ? 7 : 5) : 0;
        // 아이템의 반짝임은 26.3 에서 location 이 겹쳐 필드 이름으로 적었는데, 26.4 의 location 이 그 필드 이름과 같다
        String pipeline = OldNames.of(rt).getLocation().getPath().replaceFirst("^pipeline/", "");
        if (!pipeline.startsWith("item_")) pipeline = OldNames.pipeline(rt);
        Object binding = ((Map)get(get(rt, "state"), "textures")).get("Sampler0");
        String texture = get(binding, "location").toString().replaceFirst("^minecraft:", "");
        if (texture.startsWith("textures/entity/player/")) texture = "skin";
        int stride = rt.format().getVertexSize();
        // ENTITY의 마지막 패딩 바이트까지 매번 같은 값이어야 한다.
        try (var storage = new ByteBufferBuilder(8192)) {
            MemoryUtil.memSet(storage.reserve(8192), 0, 8192);
            storage.build().close();
            var b = new BufferBuilder(storage, rt.primitiveTopology(), rt.format());
            render.accept(b);
            try (var mesh = b.buildOrThrow()) {
                var bytes = new byte[mesh.vertexBuffer().remaining()];
                mesh.vertexBuffer().get(bytes);
                out.write("\t" + phase + "," + kind + "," + pipeline + "," + texture + "," + (rt.sortOnUpload() ? 1 : 0)
                    + "," + stride + "," + HexFormat.of().formatHex(bytes));
                vertices += bytes.length / stride;
                ++draws;
            }
        }
    }
    @Override public Object invoke(Object proxy, Method method, Object[] a) throws Throwable {
        if (method.isDefault()) return InvocationHandler.invokeDefault(proxy, method, a);
        // 바닐라처럼 자세는 복사하되 팔 모델은 공유한다. 양손 제출이 끝난 뒤 소매 표시가 결정된다.
        for (int i = 0; i < a.length; ++i) if (a[i] instanceof PoseStack original) {
            var copy = new PoseStack();
            copy.last().set(original.last());
            a[i] = copy;
        }
        pending.add(() -> emit(method, a));
        return null;
    }
    static void emit(Method method, Object[] a) throws Exception {
        switch (method.getName()) {
            case "submitItem" -> {
                Identifier id = Identifier.withDefaultNamespace("probe/" + ((ItemDisplayContext)a[1]).getSerializedName());
                record(RenderTypes.entityCutout(id), 2, b -> probe.render((PoseStack)a[0], b, (int)a[2], (int)a[3]));
                var item = new ItemFeatureRenderer.Submit(((PoseStack)a[0]).last(), (ItemDisplayContext)a[1], (int)a[2], (int)a[3],
                    (int)a[4], (int[])a[5], ((ItemQuads)a[6]).solid(), (ItemStackRenderState.FoilType)a[7]);
                record(item.quads().getFirst().materialInfo().itemRenderType(), 5, b -> pass.prepare(item, b));
            }
            case "submitModel" -> {
                Model m = (Model)a[0];
                m.setupAnim(a[1]);
                record((RenderType)a[3], 2, b -> m.renderToBuffer((PoseStack)a[2], b, (int)a[4], (int)a[5], (int)a[6]));
            }
            case "submitCustomGeometry" -> record((RenderType)a[1], 6,
                b -> ((SubmitNodeCollector.CustomGeometryRenderer)a[2]).render(((PoseStack)a[0]).last(), b));
            default -> throw new UnsupportedOperationException(method.toString());
        }
    }

    static InteractionHand hand(int index) { return index == 1 ? InteractionHand.OFF_HAND : InteractionHand.MAIN_HAND; }
    static ItemStack stack(String token) throws Exception {
        if (token.equals("air")) return ItemStack.EMPTY;
        String name = switch (token) {
            case "charged" -> "crossbow";
            case "worn", "guard" -> "iron_sword";
            case "pair" -> "apple";
            default -> token;
        };
        Identifier id = Identifier.withDefaultNamespace(name);
        var item = new ItemStack(BuiltInRegistries.ITEM.getValue(id));
        if (item.isEmpty()) throw new IllegalArgumentException(token);
        if (!properties.containsKey(id)) {
            var json = JsonParser.parseString(Files.readString(Path.of("dev/ref/vanilla/assets/minecraft/items/" + name + ".json")));
            properties.put(id, ClientItem.Properties.MAP_CODEC.codec().parse(JsonOps.INSTANCE, json).getOrThrow());
        }
        switch (token) {
            case "charged" -> item.set(DataComponents.CHARGED_PROJECTILES, ChargedProjectiles.ofNonEmpty(List.of(new ItemStack(Items.ARROW))));
            case "guard" -> item.set(DataComponents.BLOCKS_ATTACKS, new ItemStack(Items.SHIELD).get(DataComponents.BLOCKS_ATTACKS));
            case "worn" -> item.set(DataComponents.DAMAGE, 8);
            case "pair" -> item.setCount(2);
            case "filled_map" -> item.set(DataComponents.MAP_ID, new MapId(7));
        }
        return item;
    }
    static void ticks() throws Exception {
        var hands = new FirstPersonHandsAndItems();
        var tokens = new IdentityHashMap<ItemStack,String>();
        tokens.put(ItemStack.EMPTY, "air");
        int n = 0;
        for (String pair : List.of("air air", "iron_sword shield", "worn shield", "guard shield", "apple bow", "pair bow",
                "charged shield", "bow charged", "apple charged", "crossbow shield", "iron_spear air", "air air")) {
            String[] ids = pair.split(" ");
            for (int i = 0; i < 7; ++i, ++n) {
                player.main = stack(ids[0]);
                player.off = stack(ids[1]);
                tokens.put(player.main, ids[0]);
                tokens.put(player.off, ids[1]);
                if (n == 42 || n == 49) properties.put(Identifier.withDefaultNamespace("crossbow"), new ClientItem.Properties(false, false, 1));
                if (n == 56) properties.remove(Identifier.withDefaultNamespace("crossbow"));
                player.busy = n == 5 || n == 6 || n == 54 || n == 55;
                player.swap = n >= 68 && n <= 72 ? (n - 67) * .2f : 1;
                player.use = i == 3 ? 0 : i == 4 ? 1 : -1;
                int used = n == 25 ? 1 : n == 46 ? 0 : -1;
                if (used >= 0) hands.itemUsed(hand(used));
                hands.tick(player);
                var selection = FirstPersonHandsAndItems.evaluateWhichHandsToRender(player);
                write("T", ids[0], ids[1], player.busy, player.use, used, player.getItemSwapScale(1),
                    mc.getItemModelResolver().shouldPlaySwapAnimation(player.main), mc.getItemModelResolver().shouldPlaySwapAnimation(player.off),
                    get(hands,"oMainHandHeight"), get(hands,"mainHandHeight"), get(hands,"oOffHandHeight"), get(hands,"offHandHeight"),
                    tokens.get(get(hands, "mainHandItem")), tokens.get(get(hands, "offHandItem")), selection.renderMainHand, selection.renderOffHand);
                finish();
            }
        }
    }

    static int sample;
    static void pose(String main, String off, int flags, int use, int elapsed, int swinging, SwingAnimationType type, float attack) throws Exception {
        int n = sample++;
        boolean rotated = n % 3 == 1, small = (flags & 2) != 0, data = (flags & 16) != 0;
        set(mc.getEntityRenderDispatcher(), "playerRenderers", Map.of(PlayerModelType.WIDE, small ? slim : wide));
        var state = new PlayerRenderState();
        var p = state.avatarRenderState = new AvatarRenderState();
        var s = state.firstPersonHandsAndItems;
        player.main = stack(main);
        player.off = stack(off);
        player.use = use;
        player.remaining = use < 0 ? 0 : Math.max(1, player.getUseItem().getUseDuration(player) - elapsed);
        player.left = (flags & 1) != 0;
        p.mainArm = player.getMainArm();
        p.showLeftSleeve = n % 3 != 2;
        p.showRightSleeve = n % 4 != 3;
        p.isInvisible = (flags & 4) != 0;
        p.isAutoSpinAttack = (flags & 8) != 0;
        p.isUsingItem = player.isUsingItem();
        p.useItemHand = player.getUsedItemHand();
        p.currentSwing = player.swing = type == null ? null : new LivingEntity.SwingDescription(hand(swinging), new SwingAnimation(type, 6), 6);
        p.swingAnimation = attack;
        p.ticksSinceKineticHitFeedback = new float[]{0, 1.25f, 2, 3.375f, 6, 9.5f, 12}[n % 7];
        p.lightCoords = n % 2 == 0 ? 0xb00060 : 0xe00030;
        p.xRot = player.pitch = n % 5 == 0 ? 0 : -37.125f + n % 11 * 11;
        player.yaw = n % 5 == 0 ? 0 : 153.75f - n % 9 * 31;
        player.xBobO = player.pitch - (n % 5) * 2.25f;
        player.yBobO = player.yaw + (n % 5) * 1.625f;
        player.xBob = player.pitch;
        player.yBob = player.yaw;
        float t = new float[]{0, .375f, .625f, .9375f, 1}[n % 5];
        var hands = new FirstPersonHandsAndItems();
        set(hands, "mainHandItem", player.main);
        set(hands, "offHandItem", player.off);
        set(hands, "oMainHandHeight", n % 2 == 0 ? 1f : .2f);
        set(hands, "mainHandHeight", n % 3 == 0 ? 1f : .6f);
        set(hands, "oOffHandHeight", n % 4 == 0 ? .4f : .8f);
        set(hands, "offHandHeight", n % 2 == 0 ? .8f : 1f);
        hands.extractRenderState(player, t, s);
        if (data) {
            s.hasMainHandMapData = player.main.has(DataComponents.MAP_ID);
            s.hasOffHandMapData = player.off.has(DataComponents.MAP_ID);
            s.mainHandMapRenderState.texture = s.offHandMapRenderState.texture = Identifier.withDefaultNamespace("map_7");
            for (int i = 0; i < 2; ++i) {
                var mark = new MapRenderState.MapDecorationRenderState();
                mark.x = (byte)(i*50-33); mark.y = (byte)(66-i*71); mark.rot = (byte)(i*7+3);
                mark.atlasSprite = blank(TextureAtlasSprite.class);
                set(mark.atlasSprite, "atlasLocation", Identifier.withDefaultNamespace("textures/atlas/map_decorations.png"));
                set(mark.atlasSprite, "u0", .125f); set(mark.atlasSprite, "v0", .25f);
                set(mark.atlasSprite, "u1", .375f); set(mark.atlasSprite, "v1", .5f);
                s.mainHandMapRenderState.decorations.add(mark);
                s.offHandMapRenderState.decorations.add(mark);
            }
        }
        write("H", main, off, player.left, small, p.showLeftSleeve, p.showRightSleeve, p.isInvisible, p.isAutoSpinAttack, s.isScoping,
            t, s.viewXRot, s.viewYRot, s.xBob, s.yBob, p.xRot, p.swingAnimation, type == null ? "null" : type.getSerializedName(),
            s.attackHand.ordinal(), use, s.useItemRemainingTicks, p.ticksSinceKineticHitFeedback, s.mainHandUseDuration, s.offHandUseDuration,
            s.mainHandChargeDuration, s.offHandChargeDuration, s.oldMainHandHeight, s.mainHandHeight, s.mainHandSwapScale,
            s.oldOffHandHeight, s.offHandHeight, s.offHandSwapScale, data, p.lightCoords, rotated);
        var base = new PoseStack();
        if (rotated) base.mulPose(lens.view().invert(new Matrix4f()));
        renderer.submitHandsWithItems(t, base, collector, state, s);
        finish();
    }

    static void hands() throws Exception {
        for (int flags = 0; flags < 8; ++flags) {
            pose("air", "air", flags, -1, 0, 0, null, 0);
            pose("air", "shield", flags, -1, 0, 0, SwingAnimationType.WHACK, .375f);
            for (int map = 0; map < 32; map += 16) {
                pose("filled_map", "air", map + flags, -1, 0, 0, SwingAnimationType.WHACK, .25f);
                pose("filled_map", "apple", map + flags, -1, 0, 0, null, 0);
                pose("torch", "filled_map", map + flags, -1, 0, 1, SwingAnimationType.WHACK, .875f);
            }
        }
        for (int arm = 0; arm < 2; ++arm) {
            for (int hand = 0; hand < 2; ++hand) {
                for (var type : SwingAnimationType.values())
                    for (float f : new float[]{0, .03125f, .1f, .18f, .375f, .5f, .71f, .875f, 1})
                        pose("iron_sword", "diamond_spear", arm, -1, 0, hand, type, f);
                for (String id : List.of("apple", "potion", "shield", "guard", "bow", "crossbow", "charged", "trident", "brush", "spyglass",
                        "bundle", "goat_horn", "iron_sword", "wooden_spear", "diamond_spear", "netherite_spear")) {
                    int[] times = id.endsWith("_spear") ? new int[]{1,3,5,8,11,15,23,35,46,58,73,90,117,155,210,350} : new int[]{1,3,8,13,21,31};
                    for (int ticks : times)
                        pose(hand == 0 ? id : "torch", hand == 1 ? id : "shield", arm, hand, ticks, hand, SwingAnimationType.WHACK, .33f);
                }
            }
            pose("trident", "apple", arm | 8, -1, 0, 0, null, 0);
            pose("charged", "torch", arm, -1, 0, 0, null, 0);
            pose("crossbow", "charged", arm, -1, 0, 1, SwingAnimationType.STAB, .43f);
            pose("apple", "charged", arm, 0, 12, 0, null, 0);
        }
        // 26.4 는 맨손과 지도와 석궁도 휘두르는 종류와 손을 가린다 (26.3 은 언제나 WHACK 이었다)
        for (int arm = 0; arm < 2; ++arm) for (int hand = 0; hand < 2; ++hand) for (var type : SwingAnimationType.values())
            for (String pair : List.of("air shield", "filled_map air", "filled_map apple", "torch filled_map", "crossbow torch")) {
                String[] ids = pair.split(" ");
                pose(ids[0], ids[1], arm | 16, -1, 0, hand, type, .43f);
            }
    }

    static void screens() throws Exception {
        Identifier atlas = Identifier.withDefaultNamespace("textures/atlas/blocks.png");
        var fire = blank(TextureAtlasSprite.class);
        set(fire, "atlasLocation", atlas);
        set(fire, "u0", .125f); set(fire, "v0", .25f); set(fire, "u1", .21875f); set(fire, "v1", .34375f);
        var screen = new ScreenEffectRenderer(game, id -> fire);
        var block = new PlayerRenderState.BlockOverlay(atlas, .03125f, .5f, .0625f, .53125f);
        var window = game.gameRenderState().windowRenderState;
        var activation = new ItemActivation();
        for (int i = 0; i < 72; ++i) {
            var camera = new CameraRenderState();
            var p = new PlayerRenderState();
            p.avatarRenderState = new AvatarRenderState();
            p.hasPlayer = i != 15;
            camera.entityRenderState.isSleeping = i == 23;
            camera.isFirstPerson = i != 14;
            p.avatarRenderState.isSpectator = i == 22;
            boolean hide = i == 31 || i == 71;
            boolean water = (i & 2) != 0, solid = (i & 1) != 0;
            p.isOnFire = (i & 4) != 0;
            float brightness = (i % 9) * .125f, yaw = -41.375f + 13 * i, pitch = -89.875f + (i % 30) * 6;
            if (solid) p.blockOverlay = block;
            if (water) p.waterOverlay = new PlayerRenderState.WaterOverlay(
                ARGB.colorFromFloat(.1f, brightness, brightness, brightness), -yaw / 64, pitch / 64);
            if (i == 32) activation.activate(new ItemStack(Items.TOTEM_OF_UNDYING), net.minecraft.util.RandomSource.create(1234L));
            int ticks = activation.ticks();
            float x = activation.offX(), y = activation.offY(), t = (i % 7) * .125f;
            window.width = i % 2 == 0 ? 1920 : 854;
            window.height = i % 2 == 0 ? 1080 : 480;
            if (activation.isActive()) {
                var state = p.itemActivation = new PlayerRenderState.ItemActivationRenderState(activation.item().copy(), ticks, x, y);
                mc.getItemModelResolver().updateForTopItem(state.itemState, state.item, ItemDisplayContext.FIXED, null, null, 0);
            }
            write("S", p.hasPlayer, camera.entityRenderState.isSleeping, camera.isFirstPerson, p.avatarRenderState.isSpectator,
                hide, solid, water, p.isOnFire, block.u0(), block.v0(), block.u1(), block.v1(), fire.getU0(), fire.getV0(), fire.getU1(), fire.getV1(),
                brightness, yaw, pitch, ticks, x, y, window.width, window.height, t);
            var light = (Light) game.lighting();
            light.items = false;
            screen.submit(t, collector, p, camera, hide);
            if (light.items != (!hide && ticks > 0)) throw new AssertionError(i);
            finish();
            activation.tick();
        }
    }

    static void views() throws Exception {
        // 실제 장치에는 접근하지 않고 깊이 범위만 고정한다.
        var info = new DeviceInfo("", "", "", true, "", 0, null, null, Set.of(), null, null);
        set(RenderSystem.class, "DEVICE", Proxy.newProxyInstance(Hands.class.getClassLoader(), new Class[]{GpuDevice.class}, (p, m, a) -> {
            if (m.getName().equals("getDeviceInfo")) return info;
            throw new UnsupportedOperationException(m.toString());
        }));
        var calculate = Camera.class.getDeclaredMethod("calculateHudFov", float.class);
        calculate.setAccessible(true);
        var g = game.gameRenderState();
        var c = g.levelRenderState.cameraRenderState;
        var e = c.entityRenderState;
        var o = g.optionsRenderState;
        var p = g.levelRenderState.playerRenderState;
        var projection = new Projection();
        for (int n = 0; n < 96; ++n) {
            e.isLiving = n % 13 != 0;
            e.isPlayer = e.isLiving && n % 5 != 0;
            e.isDeadOrDying = player.dead = e.isLiving && n % 4 == 1;
            e.hurtTime = n % 12 - .625f;
            e.hurtDuration = 12;
            player.deathTime = n % 27;
            e.deathTime = player.deathTime + .625f;
            e.hurtDir = -149.125f + n * 7;
            e.backwardsInterpolatedWalkDistance = -n * .3125f;
            e.bob = n % 7 * .015625f;
            o.bobView = n % 3 != 1;
            o.damageTiltStrength = (n % 5) * .25f;
            p.portalEffectIntensity = n % 4 == 0 ? 0 : (n % 9) * .125f;
            p.nauseaEffectIntensity = n % 3 == 0 ? .625f : 0;
            o.screenEffectScale = n % 6 * .2f;
            p.spinningEffectAngle = 19.875f * n;
            float fov = 64 + n % 7 * 5, far = 1024 + n * 32;
            int width = n % 2 == 0 ? 1920 : 854, height = n % 2 == 0 ? 1080 : 480;
            lens.fluid = n % 3 == 0 ? FogType.LAVA : n % 3 == 1 ? FogType.WATER : FogType.NONE;
            float effect = (n % 5) * .25f;
            set(mc.options.fovEffectScale(), "value", (double)effect);
            write("V", e.isLiving, e.isPlayer, e.isDeadOrDying, e.hurtTime, e.hurtDuration, e.deathTime, e.hurtDir,
                e.backwardsInterpolatedWalkDistance, e.bob, o.bobView, o.damageTiltStrength, p.portalEffectIntensity, p.nauseaEffectIntensity,
                o.screenEffectScale, p.spinningEffectAngle, fov, width, height, far, lens.fluid != FogType.NONE, effect);
            projection.setupPerspective(.05f, far, (float)calculate.invoke(lens, .625f), width, height);
            for (float f : projection.getMatrix(new Matrix4f()).get(new float[16])) out.write(" " + f);
            projection.setupPerspective(.05f, far, fov, width, height);
            projection.getMatrix(c.projectionMatrix);
            try {
                game.renderLevel();
                throw new AssertionError("projection");
            } catch (Capture projected) {
                for (float f : projected.matrix.get(new float[16])) out.write(" " + f);
            }
            finish();
        }
    }
    static void swings() throws Exception {
        var swing = new LivingEntity.SwingState();
        int n = 0;
        for (int duration : new int[]{6, 11, 0, 1, 3, 8}) {
            for (int i = 0; i < 16; ++i, ++n) {
                // 같은 공격 재시작과 다른 손으로 전환할 때의 보간이 다르다.
                int request = switch (i) {
                    case 0, 2, 4, 6 -> (n / 16) % 2;
                    case 1, 3, 7 -> 1 - (n / 16) % 2;
                    default -> -1;
                };
                var type = SwingAnimationType.values()[(n / 16 + (i % 2)) % 3];
                boolean ok = request >= 0 && swing.startIfAble(hand(request), new SwingAnimation(type, duration), duration);
                swing.tick();
                var current = (LivingEntity.SwingDescription)get(swing, "currentSwing");
                float partial = (n % 9) * .125f;
                write("A", request, request < 0 ? "null" : type.getSerializedName(), request < 0 ? 0 : duration, ok,
                    current == null ? -1 : current.hand().ordinal(), current == null ? "null" : current.animation().type().getSerializedName(),
                    get(swing, "oldAnimation"), get(swing, "animation"), partial, swing.getAnimation(partial));
                finish();
            }
        }
    }
    static void blocking() throws Exception {
        // 돌 같은 일반 블록의 가림 판정에는 causes_suffocation 태그가 필요하다.
        var repo = ServerPacksSource.createVanillaTrustedRepository();
        repo.reload();
        repo.setSelected(List.of("vanilla"));
        try (var data = new MultiPackResourceManager(PackType.SERVER_DATA,repo.openAllSelected())) {
            TagLoader.loadTagsForExistingRegistries(data,RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY)).forEach(Registry.PendingTags::apply);
        }
        if (!Blocks.STONE.defaultBlockState().is(net.minecraft.tags.BlockTags.CAUSES_SUFFOCATION)) throw new AssertionError("block tags");
        var level = blank(ProbeLevel.class);
        set(player,"level",level);
        var test = LevelExtractor.class.getDeclaredMethod("getViewBlockingState",LocalPlayer.class,Frustum.class);
        test.setAccessible(true);
        // 뒤의 셋은 26.4 에서 가까운 면과 겹치는지로 정하게 된 블록 (Blocks.NEAR_PLANE_INTERSECTS_BOUNDS)
        var choices = List.of(Blocks.AIR,Blocks.STONE,Blocks.OAK_STAIRS,Blocks.STONE_SLAB,Blocks.GLASS,Blocks.SNOW,Blocks.OAK_SLAB,Blocks.END_PORTAL_FRAME,Blocks.ENCHANTING_TABLE,Blocks.STONECUTTER);
        var random = new Random(763);
        level.start();
        for (int i = 0; i < 240; ++i) {
            player.noPhysics = i % 23 == 0;
            player.yaw = i * 19.125f;
            player.pitch = i % 11 * 15.5f - 80;
            float fov = 70 + i % 4 * 10, aspect = i % 2 == 0 ? 16f/9 : 4f/3;
            float x = .75f + (i%5)*.125f, y = i%3 == 0 ? .984375f : .46875f + (i%7)*.015625f, z = .75f + (i%9)*.0625f;
            set(player,"dimensions",EntityDimensions.scalable(.6f,1.8f));
            set(player,"position",new Vec3(x,y,z));
            set(player,"eyeHeight",0f);
            var clip = new Matrix4f().perspective(fov * (float)(Math.PI/180),aspect,.05f,1024,false);  // 26.4 의 Camera.createCullFrustum 은 장치와 상관없이 false
            var frustum = new Frustum(lens.view(),clip);
            frustum.prepare(x,y,z);  // 26.4 는 플레이어의 눈이 아니라 카메라 자리에서 가까운 면을 잡는다
            write("B",x,y,z,player.yaw,player.pitch,fov,aspect,player.noPhysics);
            for (int j = 0; j < 8; ++j) {
                var states = choices.get(random.nextInt(choices.size())).getStateDefinition().getPossibleStates();
                var state = states.get(random.nextInt(states.size()));
                level.section.setBlockState(j&1,j>>1&1,j>>2,state,false);
                out.write(" " + Block.getId(state));
            }
            var result = (BlockState)test.invoke(null,player,frustum);
            out.write(" " + (result == null ? -1 : Block.getId(result)));
            finish();
        }
    }
    public static void main(String[] args) throws Exception {
        setup();
        Path target = Path.of(args[0]);
        Files.createDirectories(target.toAbsolutePath().getParent());
        try (var file = Files.newBufferedWriter(target)) {
            out = file;
            ticks();
            hands();
            screens();
            views();
            swings();
            layers();
            blocking();
            write("end", cases, draws, vertices);
            out.write('\n');
        }
        System.out.printf("상태 %d, 제출 %d, 정점 %d%n", cases, draws, vertices);
        System.exit(0);
    }
}
