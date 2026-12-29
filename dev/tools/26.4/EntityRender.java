import com.google.gson.JsonParser;
import com.mojang.blaze3d.vertex.*;
import com.mojang.serialization.Codec;
import com.mojang.serialization.JsonOps;
import java.io.*;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import java.util.function.Consumer;
import net.minecraft.SharedConstants;
import net.minecraft.client.model.Model;
import net.minecraft.client.model.HumanoidModel;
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
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.core.registries.Registries;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.npc.villager.*;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.ItemDisplayContext;
import net.minecraft.world.item.Items;
import net.minecraft.world.item.component.SwingAnimation;
import net.minecraft.world.item.equipment.trim.*;
import org.lwjgl.system.MemoryUtil;

// dev/tools/oracle.sh EntityRender build/entity_render.tsv
@SuppressWarnings({"rawtypes","unchecked"})
public class EntityRender implements InvocationHandler {
    static final int LIGHT = 0xb00060;
    static final Map<String, EntityType<?>> types = new TreeMap<>();
    static Map<?, EntityRendererProvider<?>> providers;
    static EntityRendererProvider.Context context;
    static net.minecraft.core.HolderLookup.Provider registries;
    static BufferedWriter out;
    static int cases, draws, vertices;
    static final List<Throwable> failures = new ArrayList<>();
    static boolean debug;
    static final CameraRenderState camera = new CameraRenderState();
    final int order;
    final List<String> submitted;
    final SubmitNodeCollector collector = (SubmitNodeCollector) Proxy.newProxyInstance(getClass().getClassLoader(),
        new Class<?>[]{SubmitNodeCollector.class}, this);
    String skin;

    EntityRender() { order = 0; submitted = new ArrayList<>(); }
    // order(n)은 원래 수집기를 바꾸지 않는다. 제출 목록만 공유한다.
    EntityRender(EntityRender parent, int order) {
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
    static <T> T empty(Class<T> cls) throws Exception {
        var u = Class.forName("sun.misc.Unsafe");
        return cls.cast(u.getMethod("allocateInstance", Class.class).invoke(field(u, "theUnsafe"), cls));
    }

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

    static EntityRenderer painting() throws Exception {
        var renderer = empty(PaintingRenderer.class);
        var atlas = empty(TextureAtlas.class);
        put(atlas, "texturesByName", Map.of(Identifier.withDefaultNamespace("front"), sprite(.25f,.5f,.625f,.75f),
            Identifier.withDefaultNamespace("back"), sprite(.125f,.25f,.25f,.375f)));
        put(renderer, "paintingsAtlas", atlas);
        return renderer;
    }

    static void windowState() throws Exception {
        var mc = empty(net.minecraft.client.Minecraft.class);
        var game = empty(net.minecraft.client.renderer.GameRenderer.class);
        var state = new net.minecraft.client.renderer.state.GameRenderState();
        state.windowRenderState.appropriateLineWidth = 2;
        put(game,"gameRenderState",state);
        put(mc,"gameRenderer",game);
        put(mc,"font",new net.minecraft.client.gui.Font(null) {
            @Override public int width(net.minecraft.network.chat.FormattedText text) { return 48; }
        });
        put(mc.getClass(),"instance",mc);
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
                if (debug) Files.write(Path.of("build/entity_models/r" + cases + "_" + submitted.size() + ".raw"), bytes);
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

    static void item(ItemStackRenderState item, ItemDisplayContext where, float depth) throws Exception {
        Field f = ItemStackRenderState.class.getDeclaredField("displayContext");
        f.setAccessible(true);
        f.set(item, where);
        item.newLayer().setExtents(() -> new org.joml.Vector3fc[]{new org.joml.Vector3f(), new org.joml.Vector3f(1,1,depth)});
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
            case "order": return new EntityRender(this, (int)a[0]).collector;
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
            case "submitText":
                probe((PoseStack)a[0], "map_label", (int)a[6], 10 << 16);
                break;
            case "submitItem":
                probe((PoseStack)a[0], ((ItemDisplayContext)a[1]).getSerializedName(), (int)a[2], (int)a[3]);
                break;
            case "submitBlockModel":
                probe((PoseStack)a[0], "block", (int)a[4], (int)a[5]);
                break;
            case "submitMovingBlock":
                probe((PoseStack)a[0], "block", LIGHT, 10 << 16);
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

    static void set(Object state, String key, String value) throws Exception {
        Field f = state.getClass().getField(key);
        Class<?> type = f.getType();
        if (type == boolean.class) f.setBoolean(state, !value.equals("0"));
        else if (type == float.class) f.setFloat(state, Float.parseFloat(value));
        else if (type == int.class) f.setInt(state, Integer.parseInt(value));
        else if (type == long.class) f.setLong(state, Long.parseLong(value));
        else if (type == double.class) f.setDouble(state, Double.parseDouble(value));
        else if (type == Identifier.class) f.set(state, Identifier.parse(value));
        else if (type == AnimationState.class) ((AnimationState)f.get(state)).start(Integer.parseInt(value));
        else if (type.isEnum()) f.set(state, Character.isDigit(value.charAt(0)) ? type.getEnumConstants()[Integer.parseInt(value)] :
            Enum.valueOf((Class)type, value.toUpperCase(Locale.ROOT)));
        else if (key.equals("variant")) {
            String animal = type.getSimpleName().replace("Variant", "").replaceAll("([a-z])([A-Z])", "$1_$2").toLowerCase(Locale.ROOT);
            var json = Files.readString(Path.of("dev/ref/mc/data/minecraft/" + animal + "_variant/" + value + ".json"));
            f.set(state, ((Codec<?>)type.getField("NETWORK_CODEC").get(null)).parse(JsonOps.INSTANCE, JsonParser.parseString(json)).getOrThrow());
        } else throw new IllegalArgumentException(key);
    }

    static void state(EntityRenderState s, int n, String options) throws Exception {
        boolean moving = n != 0;
        s.x = 1.25; s.y = -0.125; s.z = 2.75;
        s.ageInTicks = moving ? (n == 1 ? 37.375f : 86.75f) : 0;
        s.lightCoords = LIGHT;
        s.boundingBoxHeight = 1.8f; s.boundingBoxWidth = .6f; s.eyeHeight = 1.62f;
        float yaw = moving ? 53 : 0, pitch = moving ? -17 : 0;
        if (s instanceof LivingEntityRenderState l) {
            l.bodyRot = moving ? 31 : 0;
            l.yRot = yaw - l.bodyRot;
            l.xRot = pitch;
            l.walkAnimationPos = moving ? 4.75f : 0;
            l.walkAnimationSpeed = moving ? .625f : 0;
            l.hasRedOverlay = n == 2;
        } else {
            for (String key : List.of("yRot", "xRot")) {
                try { s.getClass().getField(key).setFloat(s, key.equals("yRot") ? yaw : pitch); }
                catch (NoSuchFieldException ignored) {}
            }
        }
        if (s instanceof WitherSkullRenderState skull) { skull.modelState.xRot = pitch; skull.modelState.yRot = yaw; }
        if (s instanceof ArmorStandRenderState stand) { stand.yRot = yaw; stand.wiggle = 5; }
        if (s instanceof AvatarRenderState a) a.id = 19;
        if (s instanceof PiglinRenderState piglin) piglin.isBrute = s.entityType == EntityTypes.PIGLIN_BRUTE;
        if (s instanceof LlamaRenderState llama) llama.isTraderLlama = s.entityType == EntityTypes.TRADER_LLAMA;
        if (s instanceof FishingHookRenderState hook) hook.lineOriginOffset = new net.minecraft.world.phys.Vec3(1.125,2.25,-3.5);
        if (s instanceof PaintingRenderState art) {
            art.variant = new net.minecraft.world.entity.decoration.painting.PaintingVariant(3,2,Identifier.withDefaultNamespace("front"),Optional.empty(),Optional.empty());
            art.lightCoordsPerBlock = new int[6];
            Arrays.fill(art.lightCoordsPerBlock, LIGHT);
        }
        if (s instanceof SheepRenderState sheep) sheep.headEatAngleScale = pitch * ((float)Math.PI / 180);
        if (s instanceof PhantomRenderState phantom) phantom.flapTime = 19 * 3 + s.ageInTicks;
        if (s instanceof ShulkerRenderState shulker) { shulker.yHeadRot = yaw; shulker.yBodyRot = shulker.bodyRot; }
        if (s instanceof ItemFrameRenderState frame) {
            frame.frameModel.setupModel(new org.joml.Matrix4f(), false).add(null);
            frame.isGlowFrame = s.entityType == EntityTypes.GLOW_ITEM_FRAME;
        }
        if (s instanceof TntRenderState tnt) tnt.blockState.setupModel(new org.joml.Matrix4f(), false).add(null);
        if (s instanceof FallingBlockRenderState falling) falling.movingBlockRenderState.blockState = net.minecraft.world.level.block.Blocks.SAND.defaultBlockState();
        if (s instanceof MinecartRenderState minecart) {
            long seed = 19 * 493286711L;
            minecart.offsetSeed = seed * seed * 4392167121L + seed * 98761L;
        }
        if (!options.isEmpty()) for (String option : options.split(",")) {
            String[] kv = option.split("=");
            String k = kv[0], v = kv[1];
            switch (k) {
                case "slim": break;
                case "ticks":
                    var walk = new WalkAnimationState();
                    var swing = new LivingEntity.SwingState();
                    swing.startIfAble(InteractionHand.MAIN_HAND, SwingAnimation.DEFAULT, 6);
                    for (int i = 0; i < Integer.parseInt(v); ++i) {
                        walk.update(.5f, .4f, 1);
                        swing.tick();
                    }
                    var player = (AvatarRenderState)s;
                    float t = s.ageInTicks % 1;
                    player.walkAnimationPos = walk.position(t);
                    player.walkAnimationSpeed = walk.speed(t);
                    player.swingAnimation = swing.getAnimation(t);
                    player.currentSwing = new LivingEntity.SwingDescription(InteractionHand.MAIN_HAND, SwingAnimation.DEFAULT, 6);
                    break;
                case "leash":
                    var line = new EntityRenderState.LeashState();
                    line.offset = new net.minecraft.world.phys.Vec3(.25,.375,-.75);
                    line.start = new net.minecraft.world.phys.Vec3(s.x,s.y,s.z).add(line.offset);
                    line.end = new net.minecraft.world.phys.Vec3(-1,Double.parseDouble(v),1);
                    line.startBlockLight = 2; line.endBlockLight = 11; line.endSkyLight = 8;
                    s.leashStates = List.of(line);
                    break;
                case "shadow":
                    s.shadowRadius = .5f;
                    float power = (float)(1 - (s.x*s.x+s.y*s.y+s.z*s.z)/256);
                    s.shadowPieces.add(new EntityRenderState.ShadowPiece(-.25f,-.875f,-.75f,
                        net.minecraft.world.phys.shapes.Shapes.block(), (power-.875f*.5f)*.5f));
                    break;
                case "cape":
                    var avatar = (AvatarRenderState)s;
                    var id = Identifier.withDefaultNamespace("cape");
                    avatar.skin = net.minecraft.world.entity.player.PlayerSkin.insecure(avatar.skin.body(),
                        new net.minecraft.core.ClientAsset.ResourceTexture(id, id), null, avatar.skin.model());
                    break;
                case "held":
                    ArmedEntityRenderState hand = (ArmedEntityRenderState)s;
                    hand.rightHandItemStack = new ItemStack(Items.STICK);
                    hand.rightArmPose = HumanoidModel.ArmPose.ITEM;
                    item(hand.rightHandItemState, ItemDisplayContext.THIRD_PERSON_RIGHT_HAND, 1);
                    hand.leftHandItemStack = new ItemStack(Items.STICK);
                    hand.leftArmPose = HumanoidModel.ArmPose.ITEM;
                    item(hand.leftHandItemState, ItemDisplayContext.THIRD_PERSON_LEFT_HAND, 1);
                    break;
                case "itemCount":
                    var stack = (ItemStackRenderState)s.getClass().getField("item").get(s);
                    item(stack, s instanceof ItemFrameRenderState ? ItemDisplayContext.FIXED : ItemDisplayContext.GROUND, options.contains("flat=1") ? .0625f : 1);
                    if (s instanceof ItemClusterRenderState group) group.count = ItemClusterRenderState.getRenderedAmount(Integer.parseInt(v));
                    break;
                case "flat": break;
                case "mapId":
                    var frame = (ItemFrameRenderState)s;
                    frame.mapId = new net.minecraft.world.level.saveddata.maps.MapId(Integer.parseInt(v));
                    frame.mapRenderState.texture = Identifier.withDefaultNamespace("map/" + v);
                    var decoration = new net.minecraft.client.renderer.state.MapRenderState.MapDecorationRenderState();
                    decoration.x = -35; decoration.y = 19; decoration.rot = 3;
                    decoration.atlasSprite = sprite(.25f, .5f, .625f, .75f);
                    put(decoration.atlasSprite, "atlasLocation", Identifier.withDefaultNamespace("textures/atlas/map_decorations.png"));
                    decoration.name = net.minecraft.network.chat.Component.literal("map label");
                    decoration.renderOnFrame = true;
                    frame.mapRenderState.decorations.add(decoration);
                    break;
                case "profession":
                    if (!v.equals("cleric")) throw new IllegalArgumentException(v);
                    var profession = new VillagerData(registries.lookupOrThrow(Registries.VILLAGER_TYPE).getOrThrow(VillagerType.PLAINS),
                        registries.lookupOrThrow(Registries.VILLAGER_PROFESSION).getOrThrow(VillagerProfession.CLERIC), 4);
                    s.getClass().getField("villagerData").set(s, profession);
                    break;
                case "horseGear":
                    var horse = (EquineRenderState)s;
                    horse.bodyArmorItem = new ItemStack(Items.IRON_HORSE_ARMOR);
                    horse.saddle = new ItemStack(Items.SADDLE);
                    break;
                case "wolfGear":
                    var wolfArmor = new ItemStack(Items.WOLF_ARMOR);
                    wolfArmor.setDamageValue(Integer.parseInt(v));
                    ((WolfRenderState)s).bodyArmorItem = wolfArmor;
                    break;
                case "dye":
                    var helmet = new ItemStack(Items.LEATHER_HELMET);
                    helmet.set(net.minecraft.core.component.DataComponents.DYED_COLOR, new net.minecraft.world.item.component.DyedItemColor(Integer.parseInt(v)));
                    ((HumanoidRenderState)s).headEquipment = helmet;
                    break;
                case "foil":
                    ((HumanoidRenderState)s).headEquipment.set(DataComponents.ENCHANTMENT_GLINT_OVERRIDE, true);
                    break;
                case "trim":
                    ((HumanoidRenderState)s).headEquipment.set(DataComponents.TRIM, new ArmorTrim(
                        registries.lookupOrThrow(Registries.TRIM_MATERIAL).getOrThrow(TrimMaterials.GOLD),
                        registries.lookupOrThrow(Registries.TRIM_PATTERN).getOrThrow(TrimPatterns.SENTRY)));
                    break;
                case "armor":
                    HumanoidRenderState h = (HumanoidRenderState)s;
                    h.headEquipment = new ItemStack(Items.IRON_HELMET);
                    h.chestEquipment = new ItemStack(Items.DIAMOND_CHESTPLATE);
                    h.legsEquipment = new ItemStack(Items.IRON_LEGGINGS);
                    h.feetEquipment = new ItemStack(Items.LEATHER_BOOTS);
                    break;
                case "elytra": ((HumanoidRenderState)s).chestEquipment = new ItemStack(Items.ELYTRA); break;
                case "swingAnimation":
                    ((ArmedEntityRenderState)s).currentSwing = new LivingEntity.SwingDescription(InteractionHand.MAIN_HAND, SwingAnimation.DEFAULT, 6);
                    set(s, k, v);
                    break;
                case "isPassenger":
                    ((LivingEntityRenderState)s).walkAnimationPos = ((LivingEntityRenderState)s).walkAnimationSpeed = 0;
                    set(s, k, v);
                    break;
                case "isUpsideDown":
                    LivingEntityRenderState l = (LivingEntityRenderState)s;
                    l.xRot *= -1; l.yRot *= -1;
                    set(s, k, v);
                    break;
                case "deathTime":
                    if (s instanceof EnderDragonRenderState) { set(s, k, v); break; }
                    LivingEntityRenderState dying = (LivingEntityRenderState)s;
                    dying.walkAnimationPos = dying.walkAnimationSpeed = 0;
                    dying.hasRedOverlay = true;
                    set(s, k, v);
                    break;
                default: set(s, k, v);
            }
        }
        if (s instanceof FrogRenderState frog) frog.isSwimming = frog.isInWater;
    }

    static void run(String name, int n, String options) throws Exception {
        var type = Objects.requireNonNull(types.get(name), name);
        boolean avatar = type == EntityTypes.PLAYER || type == EntityTypes.MANNEQUIN;
        EntityRenderer r = avatar ? new AvatarRenderer(context, options.contains("slim=1")) :
            name.equals("painting") ? painting() : providers.get(type).create(context);
        EntityRenderState s = r.createRenderState();
        s.entityType = type;
        state(s, n, options);
        var check = new EntityRender();
        if (avatar) check.skin = ((AvatarRenderer)r).getTextureLocation((AvatarRenderState)s).toString();
        PoseStack stack = new PoseStack();
        var offset = avatar || s instanceof ItemFrameRenderState ? r.getRenderOffset(s) : net.minecraft.world.phys.Vec3.ZERO;
        stack.translate(s.x + offset.x, s.y + offset.y, s.z + offset.z);
        r.submit(s, stack, check.collector, camera);
        if (s.displayFireAnimation) check.collector.submitFlame(stack, s, net.minecraft.util.Mth.rotationAroundAxis(
            net.minecraft.util.Mth.Y_AXIS, camera.orientation, new org.joml.Quaternionf()));
        if (!s.shadowPieces.isEmpty()) check.collector.submitShadow(stack, s.shadowRadius, s.shadowPieces);
        if (!stack.isEmpty()) throw new IllegalStateException("포즈 불균형 " + name);
        if (check.submitted.isEmpty()) {
            if (!(r instanceof NoopRenderer)) throw new IllegalStateException("제출 누락 " + name);
            check.submitted.add("empty");
        }
        out.write(name + "\t" + n + "\t" + (options.isEmpty() ? "-" : options) + "\t" + String.join("\t", check.submitted) + "\n");
        ++cases;
    }

    static void test(String names, String... options) throws Exception {
        for (String name : names.split(" ")) for (int i = 0; i < options.length; i++) {
            try { run(name, i == 0 ? 0 : i % 2 == 0 ? 2 : 1, options[i]); }
            catch (Exception | LinkageError t) {
                System.err.println("실패 " + name + " " + options[i] + " " + t);
                failures.add(t);
            }
        }
    }

    static void fixtures() throws Exception {
        test("player mannequin", "", "slim=1", "isCrouching=1,showHat=0,showJacket=0", "isPassenger=1", "swingAnimation=0.375",
            "rightArmPose=BOW_AND_ARROW", "swimAmount=0.625,isVisuallySwimming=1,isInWater=1", "isFallFlying=1,fallFlyingTimeInTicks=8",
            "deathTime=8.75", "isUpsideDown=1", "isFullyFrozen=1", "pose=sleeping,bedOrientation=2", "isSpectator=1",
            "armor=1", "elytra=1", "isAutoSpinAttack=1", "arrowCount=2,stingerCount=2", "showExtraEars=1");
        test("armor_stand", "", "isSmall=1,showArms=1", "showBasePlate=0,wiggle=1.75", "armor=1");
        test("player mannequin", "held=1", "held=1,slim=1,isCrouching=1", "dye=3442592");
        test("item", "itemCount=1,seed=3", "itemCount=47,seed=221,bobOffset=0.2", "itemCount=64,flat=1,seed=71,bobOffset=0.6");
        test("ominous_item_spawner", "itemCount=1,seed=1", "itemCount=17,seed=31");
        test("item_frame glow_item_frame", "itemCount=1,direction=2", "itemCount=1,direction=1,rotation=3");
        test("snowball egg ender_pearl eye_of_ender experience_bottle fireball small_fireball splash_potion lingering_potion", "itemCount=1", "itemCount=1");
        test("firework_rocket", "itemCount=1", "itemCount=1,isShotAtAngle=1");
        test("tnt", "fuseRemainingInTicks=21", "fuseRemainingInTicks=3.625");
        test("falling_block", "", "");
        test("fishing_bobber", "", "");
        test("painting", "direction=2", "direction=5");
        test("player mannequin", "cape=1,capeFlap=1,capeLean=0,capeLean2=0", "cape=1,capeFlap=12,capeLean=43,capeLean2=14,armor=1");
        test("area_effect_cloud marker interaction", "");
        test("arrow", "", "isTipped=1,shake=3.625");
        test("spectral_arrow", "", "shake=4.25");
        test("trident", "", "isFoil=1");
        test("llama_spit shulker_bullet dragon_fireball breeze_wind_charge wind_charge leash_knot", "", "");
        test("wither_skull", "", "isDangerous=1");
        test("experience_orb", "icon=2", "icon=9");
        test("lightning_bolt", "seed=18342", "seed=2187989");
        test("evoker_fangs", "biteProgress=0.7", "biteProgress=0.9375");
        test("cushion", "direction=2", "direction=5");
        for (String id : types.keySet()) {
            if (id.endsWith("_boat") || id.endsWith("_raft"))
                test(id, "isUnderWater=1", "isUnderWater=1,rowingTimeLeft=1.25,rowingTimeRight=2.5,hurtDir=-1,hurtTime=2.625,damageTime=4.625");
            if (id.endsWith("minecart")) test(id, "", "isNewRender=1,hurtTime=3.25,hurtDir=1,damageTime=4.5");
        }
        test("zombie husk drowned zombie_villager", "", "isAggressive=1", "isBaby=1");
        test("skeleton stray bogged parched wither_skeleton", "", "isAggressive=1", "deathTime=7.75");
        test("creeper", "", "swelling=0.35", "swelling=0.875,isPowered=1");
        test("spider cave_spider", "", "", "deathTime=3.75");
        test("slime magma_cube", "", "size=2,squish=0.25");
        test("enderman", "", "isCreepy=1");
        test("villager wandering_trader", "", "");
        test("iron_golem", "", "attackTicksRemaining=4.5");
        test("cow pig chicken", "variant=temperate", "variant=warm", "variant=cold,isBaby=1");
        test("sheep", "", "woolColor=12,headEatPositionScale=0.25,headEatAngleScale=0.6", "isSheared=1,isBaby=1");
        test("horse", "", "variant=black,markings=1", "isBaby=1,ageScale=0.5");
        test("donkey mule zombie_horse skeleton_horse", "", "");
        test("wolf", "tailAngle=0.6", "tailAngle=1.3,collarColor=8");
        test("cat", "texture=textures/entity/cat/cat_tabby.png", "texture=textures/entity/cat/cat_black.png,collarColor=10");
        test("allay", "", "isDancing=1,holdingAnimationProgress=0.3");
        test("vex", "", "isCharging=1");
        test("warden", "", "tendrilAnimation=0.4,heartAnimation=0.6,attackAnimationState=32");
        test("wither", "", "invulnerableTicks=120,isPowered=1");
        test("end_crystal", "", "showsBottom=0");
        test("ender_dragon", "", "flapTime=0.73,isSitting=1");
        test("ghast happy_ghast blaze silverfish endermite phantom snow_golem goat polar_bear hoglin zoglin bee llama trader_llama strider bat camel camel_husk armadillo creaking copper_golem breeze sniffer rabbit piglin piglin_brute giant zombified_piglin ocelot mooshroom", "", "");
        test("fox panda parrot sulfur_cube shulker", "", "");
        test("axolotl cod dolphin guardian elder_guardian glow_squid squid pufferfish salmon tropical_fish tadpole turtle nautilus frog", "", "isInWater=1");
        test("zombie_nautilus", "variant=temperate", "variant=warm");
        test("pufferfish", "puffState=1", "puffState=2");
        test("salmon", "variant=small", "variant=large");
        test("axolotl", "variant=gold", "movingFactor=0.6");
        test("frog", "", "croakAnimationState=32");
        test("guardian", "", "tailAnimation=1.4,spikesAnimation=0.7");
        test("squid", "", "tentacleAngle=0.43,xBodyRot=22,zBodyRot=36");
        test("turtle", "", "isOnLand=1,hasEgg=1");
        test("tropical_fish", "", "pattern=3,baseColor=-4342339,patternColor=-65281");
        test("oak_boat", "", "bubbleAngle=12.5");
        test("player", "ticks=3", "ticks=5", "outlineColor=-6737152", "isInvisible=1", "displayFireAnimation=1", "shadow=1");
        test("pig", "variant=warm,leash=3", "variant=cold,leash=-2");
        test("zombie", "armor=1", "isBaby=1,armor=1", "isCrouching=1,held=1", "outlineColor=-12541182");
        test("skeleton", "armor=1", "isAggressive=1,swingAnimation=0.45");
        test("armadillo", "isHidingInShell=1", "rollUpAnimationState=32");
        test("rabbit", "variant=white", "hopAnimationState=34");
        test("bat", "isResting=1", "flyAnimationState=32");
        test("pillager evoker illusioner vindicator", "armPose=CROSSED", "armPose=NEUTRAL", "armPose=ATTACKING,swingAnimation=0.375",
            "armPose=SPELLCASTING", "armPose=CROSSBOW_CHARGE,maxCrossbowChargeDuration=25,ticksUsingItem=13.375");
        test("witch", "entityId=19", "entityId=19,isHoldingItem=1");
        test("ravager", "", "attackTicksRemaining=3.5", "stunnedTicksRemaining=8.25", "roarAnimation=0.5");
        test("player mannequin", "dye=3442592,foil=1,outlineColor=-6737152", "dye=3442592,trim=1,foil=1,outlineColor=-6737152");
        test("villager zombie_villager", "profession=cleric", "profession=cleric,outlineColor=-123456");
        test("horse", "horseGear=1", "horseGear=1,markings=2,outlineColor=-339500");
        test("wolf", "wolfGear=0,tailAngle=0.6", "wolfGear=32,tailAngle=1.3,collarColor=8,outlineColor=-123456");
        test("armor_stand", "isMarker=1,outlineColor=-6737152");
        test("creeper", "isPowered=1,swelling=0.625,outlineColor=-6737152");
        test("sheep", "isBaby=1,woolColor=12,outlineColor=-123456");
        test("shulker_bullet dragon_fireball sulfur_cube slime breeze warden oak_boat", "outlineColor=-6737152");
        test("ender_dragon", "deathTime=64.25", "deathTime=184.375,outlineColor=-6737152");
        test("item_frame glow_item_frame", "direction=2,mapId=42", "direction=1,rotation=3,mapId=9");
        // 26.4 에 새로 생긴 것
        test("frostbite", "", "isAggressive=1", "isBaby=1", "armor=1", "isBaby=1,armor=1", "outlineColor=-12541182");
        test("ice_ball", "itemCount=1", "itemCount=1");
    }

    // 26.4 는 렌더러를 클라이언트 등록부에 둔다
    static void loadProviders() {
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        var table = new HashMap<EntityType<?>, EntityRendererProvider<?>>();
        for (var type : BuiltInRegistries.ENTITY_TYPE) {
            types.put(BuiltInRegistries.ENTITY_TYPE.getKey(type).getPath(), type);
            table.put(type, net.minecraft.client.core.registries.BuiltInClientRegistries.ENTITY_RENDERER.getValue(BuiltInRegistries.ENTITY_TYPE.getKey(type)));
        }
        providers = table;
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        registries = net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);
        debug = args.length > 1;
        Stubs.fill();
        windowState();
        context = new EntityRendererProvider.Context(null, null, null, empty(MapRenderer.class),
            net.minecraft.server.packs.resources.ResourceManager.Empty.INSTANCE, EntityModelSet.vanilla(), new Equipment(), null, null, null, empty(Palette.class));
        loadProviders();
        try (var file = Files.newBufferedWriter(Path.of(args[0]))) {
            out = file;
            out.write("types\t" + String.join(" ", types.keySet()) + "\n");
            fixtures();
            if (!failures.isEmpty()) throw new IllegalStateException("실패 " + failures.size(), failures.get(0));
            out.write("end\t" + cases + "\t" + draws + "\t" + vertices + "\n");
        }
        System.out.printf("상태 %d, 제출 %d, 정점 %d%n", cases, draws, vertices);
        System.exit(0);
    }
}
