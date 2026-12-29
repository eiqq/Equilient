import com.mojang.blaze3d.pipeline.MainTarget;
import com.mojang.blaze3d.platform.Lighting;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.blaze3d.vertex.*;
import com.mojang.renderpearl.api.GpuFormat;
import com.mojang.renderpearl.api.buffers.GpuBufferSlice;
import com.mojang.renderpearl.api.commands.*;
import com.mojang.renderpearl.api.device.GpuDevice;
import java.nio.*;
import java.nio.file.*;
import java.util.*;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import net.minecraft.SharedConstants;
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.PlayerSkinWidget;
import net.minecraft.client.gui.components.PlayerFaceExtractor;
import net.minecraft.client.gui.navigation.ScreenRectangle;
import net.minecraft.client.gui.render.pip.*;
import net.minecraft.client.gui.screens.LevelLoadingScreen;
import net.minecraft.client.gui.screens.inventory.*;
import net.minecraft.client.model.Model;
import net.minecraft.client.model.geom.*;
import net.minecraft.client.model.object.banner.BannerFlagModel;
import net.minecraft.client.model.object.book.BookModel;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.entity.*;
import net.minecraft.client.renderer.entity.player.AvatarRenderer;
import net.minecraft.client.renderer.entity.state.*;
import net.minecraft.client.renderer.feature.FeatureRenderDispatcher;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.client.renderer.rendertype.RenderType;
import net.minecraft.client.renderer.state.MapRenderState;
import net.minecraft.client.renderer.state.gui.*;
import net.minecraft.client.renderer.state.gui.pip.*;
import net.minecraft.client.renderer.texture.UvMapping;
import net.minecraft.client.renderer.texture.TextureHandle;
import net.minecraft.client.renderer.texture.TextureManager;
import net.minecraft.client.renderer.texture.TextureResources;
import net.minecraft.client.gui.GuiPipeline;
import net.minecraft.client.gui.screens.social.EntityPortraitWidget;
import net.minecraft.client.resources.model.geometry.ItemQuads;
import net.minecraft.core.ClientAsset;
import net.minecraft.core.BlockPos;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.core.registries.Registries;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.animal.camel.Camel;
import net.minecraft.world.entity.animal.equine.Horse;
import net.minecraft.world.entity.animal.nautilus.Nautilus;
import net.minecraft.world.entity.decoration.ArmorStand;
import net.minecraft.world.entity.player.*;
import net.minecraft.world.item.*;
import net.minecraft.world.level.block.entity.*;
import net.minecraft.world.level.block.Blocks;
import org.joml.Matrix3x2fStack;
import org.joml.Matrix4f;
import org.joml.Quaternionfc;
import org.joml.Vector3fc;
import org.lwjgl.system.MemoryUtil;

// dev/tools/oracle.sh Pictures build/pictures/oracle.tsv
// 월드 대신 정해 둔 상태를 꺼내 준다. 마우스 회전부터 텍스처에 그려 붙이기까지는 실제 GUI 경로다.
@SuppressWarnings({"rawtypes", "unchecked"})
public class Pictures extends EntityRender {
    static final HexFormat HEX = HexFormat.of();
    static final Identifier SKIN = Identifier.withDefaultNamespace("skin");
    static EntityRenderDispatcher dispatcher;
    static GuiGraphicsExtractor graphics;
    static Input input;
    static ArmorStand dummy;
    static Capture capture;
    static GuiEntityRenderer entity;
    static GuiBookModelRenderer book;
    static GuiBannerResultRenderer banner;
    static GuiSkinRenderer skinRenderer;
    static GuiRenderState gui;
    static SmithingScreen smithing;
    static int guiCases, cubes, spins;

    static String hex(ByteBuffer buffer) {
        var data = new byte[buffer.remaining()];
        buffer.duplicate().get(data);
        return HEX.formatHex(data);
    }

    static String hex(Matrix4f matrix) {
        var bytes = ByteBuffer.allocate(64).order(ByteOrder.LITTLE_ENDIAN);
        bytes.asFloatBuffer().put(matrix.get(new float[16]));
        return hex(bytes);
    }

    static String hex(GpuBufferSlice s) {
        return hex(((Fonts.Buffer)s.buffer()).data().slice((int)s.offset(), (int)s.length()));
    }

    // GPU가 보는 슬라이스를 그대로 기록한다. std140의 vec3 사이 패딩은 셰이더가 읽지 않는다.
    static void gpu() throws Exception {
        RenderSystem.initRenderThread();
        Fonts.installDevice();
        var base = RenderSystem.getDevice();
        RenderPass pass = Fonts.fake(RenderPass.class, (p,m,a) -> switch (m.getName()) {
            case "setUniform", "close" -> null;
            default -> throw new UnsupportedOperationException(m.toString());
        });
        CommandEncoder encoder = Fonts.fake(CommandEncoder.class, (p,m,a) -> switch (m.getName()) {
            case "clearColorAndDepthTextures" -> null;
            case "createRenderPass" -> {
                if (cubeView != null) throw new CubemapReady();
                yield pass;
            }
            case "writeToBuffer" -> {
                var s = (GpuBufferSlice)a[0];
                var dst = ((Fonts.Buffer)s.buffer()).data();
                dst.duplicate().position((int)s.offset()).put(((ByteBuffer)a[1]).duplicate());
                if (s.length() == 64 && ((ByteBuffer)a[1]).remaining() == Lighting.UBO_SIZE)
                    dst.putInt((int)s.offset()+12, 0);
                yield null;
            }
            default -> throw new UnsupportedOperationException(m.toString());
        });
        put(RenderSystem.class, "DEVICE", Fonts.fake(GpuDevice.class, (p,m,a) -> {
            if (m.getName().equals("createCommandEncoder")) return encoder;
            if (m.getName().equals("createBuffer") && a[2] instanceof ByteBuffer src)
                return new Fonts.Buffer(MemoryUtil.memAlloc(src.remaining()).put(src.duplicate()).flip());
            return m.invoke(base, a);
        }));
        put(Minecraft.getInstance().gameRenderer, "lighting", new Lighting());
    }

    static class Input extends EntityRenderer<LivingEntity,LivingEntityRenderState> {
        LivingEntityRenderState state;
        Input() { super(context); }
        public LivingEntityRenderState createRenderState() { return state; }
        public void extractRenderState(LivingEntity e, LivingEntityRenderState s, float partial) {
            if (partial != 1) throw new AssertionError(partial);
        }
        protected void finalizeRenderState(LivingEntity e, LivingEntityRenderState s) {}
    }

    // EntityRender와 같은 수집기로 마디 정점과 장비 순서, 손에 든 것의 기준 모델을 비교한다.
    static class Nodes extends SubmitNodeStorage {
        final EntityRender result = new EntityRender();
        public SubmitNodeCollection order(int n) {
            var target = result.collector.order(n);
            return new SubmitNodeCollection(false, seeThrough()) {
                public <S> void submitModel(Model<? super S> m, S s, PoseStack stack, RenderType type, int light, int overlay,
                        int tint, UvMapping mapping, int outline) {
                    target.submitModel(m,s,stack,type,light,overlay,tint,mapping,outline);
                }
                public void submitItem(PoseStack stack, ItemDisplayContext where, int light, int overlay, int outline,
                        int[] tints, ItemQuads quads, ItemStackRenderState.FoilType foil) {
                    target.submitItem(stack,where,light,overlay,outline,tints,quads,foil);
                }
            };
        }
    }

    static class Capture extends FeatureRenderDispatcher {
        String view;
        Capture() { super(null,null,null,null,null); }
        public PreparedFrame prepareFrame(SubmitNodeStorage storage) {
            view = hex(RenderSystem.getModelViewMatrixCopy());
            return new PreparedFrame() {
                public void executeSolid(RenderPass pass) {}
                public void executeTranslucent(RenderPass pass) {}
                public void executeTranslucentAfterTerrain(RenderPass pass) {}
                public void executeSeeThrough(RenderPass pass) {}
                public void executeAlwaysOnTop(RenderPass pass) {}
                public void close() {}
            };
        }
    }

    static void reset() throws Exception {
        gui = new GuiRenderState();
        put(graphics, "guiRenderState", gui);
        graphics.pose().identity();
    }

    static String vertices(GuiElementRenderState element) {
        var p = element.pipeline().pipeline();
        try (var buf = new ByteBufferBuilder(256)) {
            var writer = new BufferBuilder(buf,p.getPrimitiveTopology(),p.getVertexFormatBinding(0));
            element.buildVertices(writer);
            try (var mesh = writer.buildOrThrow()) { return hex(mesh.vertexBuffer()); }
        }
    }

    static void record(String kind, String options, float x, float y, float height, String skinId) throws Exception {
        var states = new ArrayList<PictureInPictureRenderState>();
        gui.forEachPictureInPicture(states::add);
        if (states.size() != 1) throw new AssertionError(states);
        var s = states.getFirst();
        int scale = Minecraft.getInstance().gameRenderer.gameRenderState().windowRenderState.guiScale;
        var nodes = new Nodes();
        nodes.result.skin = skinId;
        PictureInPictureRenderer renderer = switch (s) {
            case GuiBookModelRenderState b -> book;
            case GuiSkinRenderState b -> skinRenderer;
            case GuiBannerResultRenderState b -> banner;
            case GuiEntityRenderState b -> entity;
            default -> throw new AssertionError(s);
        };
        Fonts.field(PictureInPictureRenderer.class, "submitNodeStorage").set(renderer, nodes);
        RenderSystem.setShaderLights(null);
        renderer.prepare(s, gui, capture, scale);
        var lights = RenderSystem.getShaderLights();
        var entry = Lighting.Entry.values()[(int)(lights.offset()/64)];
        var blits = new ArrayList<GuiElementRenderState>();
        gui.forEachElement(blits::add, GuiRenderState.TraverseRange.ALL);
        if (blits.size()!=1 || nodes.result.submitted.isEmpty()) throw new AssertionError(kind);
        var blit = (BlitRenderState)blits.getFirst();
        var tex = blit.textureSetup().texure0();
        var p = blit.pipeline();
        if (p != GuiPipeline.TEXTURED_PREMULTIPLIED_ALPHA) throw new AssertionError(p);
        float pivot = s instanceof GuiSkinRenderState skin ? skin.pivotY() : 0;
        out.write(kind+"\t"+(options.isEmpty() ? "-" : options)+"\t"+scale+"\t"+s.x0()+"\t"+s.y0()+"\t"+
            (s.x1()-s.x0())+"\t"+(s.y1()-s.y0())+"\t"+s.scale()+"\t"+x+"\t"+y+"\t"+height+"\t"+pivot+"\t"+
            tex.getWidth(0)+"\t"+tex.getHeight(0)+"\t"+entry+"\t"+hex(lights)+"\t"+hex(RenderSystem.getProjectionMatrixBuffer())+
            "\t"+capture.view+"\t"+vertices(blit)+"\t"+String.join("\t",nodes.result.submitted)+"\n");
        ++cases;
    }

    // 26.4 는 눈을 기준으로 마우스를 바라본다 (EntityPortraitWidget). 눈높이는 그 높이를 가진 자세나 새끼의 것이고, 시험하려고 줄인 크기는 같은 비율로 줄인다
    static float eye(String name, float height) throws Exception {
        var sizes = new ArrayList<EntityDimensions>();
        sizes.add(types.get(name).getDimensions());
        switch (name) {
            case "player" -> sizes.addAll(((Map<?,EntityDimensions>)field(Avatar.class,"POSES")).values());
            case "horse" -> sizes.add((EntityDimensions)field(Horse.class,"BABY_DIMENSIONS"));
            case "camel" -> sizes.add((EntityDimensions)field(Camel.class,"BABY_STANDING_DIMENSIONS"));
            case "nautilus" -> sizes.add((EntityDimensions)field(Nautilus.class,"BABY_DIMENSIONS"));
        }
        for (var d : sizes) if (d.height() == height) return d.eyeHeight();
        return sizes.getFirst().eyeHeight() * (height / sizes.getFirst().height());
    }

    static void entity(String name, String options, int n, float x, float y, float height) throws Exception {
        reset();
        var type = types.get(name);
        boolean player = name.equals("player");
        EntityRenderer r = player ? new AvatarRenderer(context, options.contains("slim=1")) : providers.get(type).create(context);
        var s = (LivingEntityRenderState)r.createRenderState();
        s.entityType = type;
        state(s,0,options);
        s.boundingBoxHeight = height;
        s.eyeHeight = eye(name, height);
        s.ageInTicks = 1;
        String skinId = null;
        if (player) {
            skinId = ((AvatarRenderer)r).getTextureLocation((AvatarRenderState)s).toString();
            put(dispatcher,"playerRenderers",Map.of(PlayerModelType.WIDE, r));
        }
        put(dispatcher,"renderers",Map.of(type,r,EntityTypes.PIG,input));
        if (s instanceof ArmorStandRenderState a) {
            smithing.slotChanged(null,3,a.headEquipment.isEmpty() ? a.chestEquipment : a.headEquipment);
            var stand = (ArmorStandRenderState)field(smithing,"armorStandPreview");
            graphics.entity(stand,25,(Vector3fc)field(SmithingScreen.class,"ARMOR_STAND_TRANSLATION"),
                (Quaternionfc)field(SmithingScreen.class,"ARMOR_STAND_ANGLE"),null,121,20,161,80);
        } else {
            input.state = s;
            put(graphics,"mouseX",(int)x);
            put(graphics,"mouseY",(int)y);
            if (!player) EntityPortraitWidget.extractEntityInInventoryFollowsMouse(graphics,26,18,78,70,17,.25f,dummy);
            else if (n == 1) EntityPortraitWidget.extractEntityInInventoryFollowsMouse(graphics,73,6,105,49,20,.0625f,dummy);
            else EntityPortraitWidget.extractEntityInInventoryFollowsMouse(graphics,26,8,75,78,30,.0625f,dummy);
        }
        record(name,options,x,y,height,skinId);
    }

    static void fixtures(int scale) throws Exception {
        Minecraft.getInstance().gameRenderer.gameRenderState().windowRenderState.guiScale = scale;
        for (int n=0; n<3; ++n) {
            float x = new float[]{50,231,-45}[n];  // 26.4 의 마우스 자리는 정수다
            float y = new float[]{43,13,109}[n];
            for (String opt : List.of("", "slim=1", "isCrouching=1", "isPassenger=1", "held=1", "armor=1",
                    "armor=1,trim=1,foil=1", "elytra=1", "cape=1,capeFlap=1", "slim=1,held=1,isCrouching=1,armor=1"))
                entity("player", opt, n, x, y, opt.contains("isCrouching") ? 1.5f : 1.8f);
            for (String name : List.of("horse", "camel", "nautilus")) {
                float h = types.get(name).getHeight();
                entity(name, "", n, x, y, h);
                float baby = name.equals("nautilus") ? ((EntityDimensions)field(Nautilus.class,"BABY_DIMENSIONS")).height() : h*.5f;
                entity(name, "isBaby=1,ageScale=0.5", n, x, y, baby);
            }
            entity("horse", "horseGear=1", n, x, y, types.get("horse").getHeight());
            entity("horse", "isBaby=1,ageScale=0.5", n, x, y, ((EntityDimensions)field(Horse.class,"BABY_DIMENSIONS")).height());
            entity("camel", "isBaby=1,ageScale=0.6", n, x, y, ((EntityDimensions)field(Camel.class,"BABY_STANDING_DIMENSIONS")).height());
            entity("player", "scale=1.75", n, x, y, types.get("player").getHeight()*1.75f);
            entity("player", "walkAnimationPos=4.75,walkAnimationSpeed=0.625", n, x, y, 1.8f);
            entity("player", "pose=fall_flying,isFallFlying=1,fallFlyingTimeInTicks=8,elytra=1", n, x, y, .6f);
        }
        for (String opt : List.of("", "dye=3442592", "dye=3442592,trim=1", "elytra=1"))
            entity("armor_stand", opt, 0, 210, 25, 1.975f);
        for (float open : new float[]{0,.375f,1}) for (float flip : new float[]{-1.25f,.1875f,4.875f}) {
            reset();
            graphics.book(new BookModel(context.bakeLayer(ModelLayers.BOOK)),(Identifier)field(EnchantmentScreen.class,"ENCHANTING_BOOK_LOCATION"),
                40,open,flip,14,14,52,45);
            record("book","",open,flip,0,null);
        }
        for (boolean small : new boolean[]{false,true}) for (int n=0; n<3; ++n) {
            reset();
            var body = new ClientAsset.ResourceTexture(SKIN,SKIN);
            var skin = PlayerSkin.insecure(body,null,null,small ? PlayerModelType.SLIM : PlayerModelType.WIDE);
            var widget = new PlayerSkinWidget(63,96,context.getModelSet(),() -> skin);
            widget.setPosition(11,14);
            if (n != 0) invokeRenderer(widget,"onDrag",null,n == 1 ? 15.5 : -26.25,n == 1 ? -47.0 : 16.0);
            invokeRenderer(widget,"extractWidgetRenderState",graphics);
            record("skin",small ? "slim=1" : "",(float)field(widget,"rotationX"),(float)field(widget,"rotationY"),0,SKIN.toString());
        }
        for (boolean layers : new boolean[]{false,true}) {
            reset();
            var patterns = registries.lookupOrThrow(Registries.BANNER_PATTERN);
            var b = new BannerPatternLayers.Builder();
            if (layers) b.add(patterns.getOrThrow(BannerPatterns.CREEPER),DyeColor.RED)
                         .add(patterns.getOrThrow(BannerPatterns.STRIPE_LEFT),DyeColor.LIME);
            graphics.bannerPattern(new BannerFlagModel(context.bakeLayer(ModelLayers.STANDING_BANNER_FLAG)),DyeColor.BLUE,b.build(),141,8,161,48);
            record("banner",layers ? "layers=2" : "",0,0,0,null);
        }
    }

    // 그림만 바꾸는 팩도 기하를 그대로 쓴다. 식별자를 라벨로 보존해 결합 순서까지 검사한다.
    static class Labels extends TextureManager {
        Labels() { super(null); }
        public TextureHandle getTexture(Identifier id) {
            var texture = new Fonts.Page(id.toString(),GpuFormat.RGBA8_UNORM,1,1);
            return new TextureResources(texture,new Fonts.View(texture),null);
        }
    }

    static void elements(String prefix) throws Exception {
        var list = new ArrayList<GuiElementRenderState>();
        gui.forEachElement(list::add,GuiRenderState.TraverseRange.ALL);
        if (list.isEmpty()) throw new AssertionError(prefix);
        out.write(prefix);
        for (var e : list) {
            var textures = e.textureSetup();
            String name = textures.texure0().texture().getLabel();
            if (textures.texure1()!=null) name += ","+textures.texure1().texture().getLabel();
            String pipeline = OldNames.pipeline(e.pipeline().pipeline());
            out.write("\t"+pipeline+"\t"+name+"\t"+vertices(e));
        }
        out.newLine();
    }
    static void gui(String kind, int scale, Object options) throws Exception {
        elements("gui\t"+kind+"\t"+scale+"\t"+options);
        ++guiCases;
    }
    static void flat(int scale) throws Exception {
        for (int n=0; n<4; ++n) {
            reset();
            PlayerFaceExtractor.extractRenderState(graphics,SKIN,17,21,24,(n&1)!=0,(n&2)!=0,0xcab27453);
            gui("face",scale,n);
        }
        for (String kind : List.of("standing","wall","hanging")) {
            reset();
            boolean hanging = kind.equals("hanging");
            var block = kind.equals("wall") ? Blocks.OAK_WALL_SIGN : Blocks.OAK_SIGN;
            var screen = hanging ?
                new HangingSignEditScreen(new HangingSignBlockEntity(BlockPos.ZERO,Blocks.OAK_HANGING_SIGN.defaultBlockState()),SignTextSlot.BACK,false) :
                new SignEditScreen(new SignBlockEntity(BlockPos.ZERO,block.defaultBlockState()),SignTextSlot.FRONT,false);
            graphics.pose().translate(160,hanging ? 125 : 90);
            invokeRenderer(screen,"extractSignBackground",graphics);
            gui("sign",scale,kind);
        }
        for (float size : new float[]{.226f,.34f,.45f}) {
            reset();
            var map = new MapRenderState();
            map.texture = Identifier.withDefaultNamespace("map/42");
            for (boolean shown : new boolean[]{false,true}) {
                var d = new MapRenderState.MapDecorationRenderState();
                d.x=-35; d.y=19; d.rot=3; d.renderOnFrame=shown;
                d.atlasSprite = sprite(.25f,.5f,.625f,.75f);
                put(d.atlasSprite,"atlasLocation",Identifier.withDefaultNamespace("map_decorations"));
                map.decorations.add(d);
            }
            graphics.pose().translate(71,17).scale(size,size);
            graphics.map(map);
            gui("map",scale,size);
        }
        reset();
        var loading = new LevelLoadingScreen(null,LevelLoadingScreen.Reason.END_PORTAL);
        loading.width=320;
        loading.height=240;
        loading.extractBackground(graphics);
        gui("portal",scale,"-");
    }

    static String cubeView;
    static class CubemapReady extends RuntimeException {}
    static class Transforms extends DynamicGpuData {
        public GpuBufferSlice writeTransform(Matrix4f matrix) {
            cubeView = hex(matrix);
            return null;
        }
    }
    static void panorama() throws Exception {
        var minecraft = Minecraft.getInstance();
        var state = minecraft.gameRenderer.gameRenderState();
        var timer = new DeltaTracker.Timer(20,0,ms -> ms);
        put(minecraft,"deltaTracker",timer);
        var panorama = new Panorama();
        // 회전 누적과 각도 경계를 한 흐름에서 본다.
        for (double[] pair : new double[][]{{0,1},{.75,1},{.375,0},{.0625,.35},{2.7,.625},{7,256},{1.75,1},{.4,.177}}) {
            reset();
            put(timer,"realtimeDeltaTicks",(float)pair[0]);
            state.optionsRenderState.panoramaSpeed=pair[1];
            panorama.extractRenderState(graphics,320,240);
            elements("spin\t"+timer.getRealtimeDeltaTicks()+"\t"+pair[1]+"\t"+state.guiRenderState.panoramaRenderState.spin());
            ++spins;
        }
        // 모서리 색이 여섯 면과 상하·좌우를 모두 구분하는 팩.
        var bytes = new java.io.ByteArrayOutputStream();
        try (var zip = new ZipOutputStream(bytes)) {
            for (int i=0; i<6; ++i) {
                var entry = new ZipEntry("assets/minecraft/textures/gui/title/background/panorama_"+i+".png");
                entry.setTime(946684800000L);
                zip.putNextEntry(entry);
                var img = new java.awt.image.BufferedImage(2,2,java.awt.image.BufferedImage.TYPE_INT_ARGB);
                for (int y=0; y<2; ++y) for (int x=0; x<2; ++x)
                    img.setRGB(x,y,0xff000000 | ((i+1)<<16) | ((x+1)<<8) | (y+1));
                javax.imageio.ImageIO.write(img,"png",zip);
                zip.closeEntry();
            }
        }
        out.write("cubePack\t"+HEX.formatHex(bytes.toByteArray())+"\n");
        out.write("faces");
        for (String suffix : (String[])field(net.minecraft.client.renderer.texture.CubemapTextureProvider.class,"SUFFIXES"))
            out.write("\t"+suffix.substring(1,suffix.indexOf('.')));
        out.newLine();
        put(RenderSystem.class, "dynamicGpuData", empty(Transforms.class));
        put(Minecraft.getInstance().gameRenderer,"mainRenderTarget",empty(MainTarget.class));
        var window = Minecraft.getInstance().gameRenderer.gameRenderState().windowRenderState;
        try (var cube = new CubeMap(Identifier.withDefaultNamespace("textures/gui/title/background/panorama"))) {
            var points = ((Fonts.Buffer)field(cube,"vertexBuffer")).data();
            for (int[] size : new int[][]{{854,480},{1920,1080},{673,927}}) for (float yaw : new float[]{0,-.1f,-41.25f,178.125f}) {
                window.width=size[0];
                window.height=size[1];
                cubeView = null;
                try { cube.render(10,yaw); throw new AssertionError(); }
                catch (CubemapReady done) {
                    out.write("panorama\t"+size[0]+"\t"+size[1]+"\t"+yaw+"\t"+hex(RenderSystem.getProjectionMatrixBuffer())+
                              "\t"+cubeView+"\t"+hex(points)+"\n");
                    ++cubes;
                }
            }
        }
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        registries = net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);
        Stubs.fill();
        windowState();
        gpu();
        dispatcher = empty(EntityRenderDispatcher.class);
        put(Minecraft.getInstance(),"entityRenderDispatcher",dispatcher);
        context = new EntityRendererProvider.Context(dispatcher,null,null,empty(MapRenderer.class),
            net.minecraft.server.packs.resources.ResourceManager.Empty.INSTANCE,EntityModelSet.vanilla(),new Equipment(),null,null,null,empty(Palette.class));
        loadProviders();
        input = new Input();
        dummy = empty(ArmorStand.class);
        Fonts.field(Entity.class,"type").set(dummy,EntityTypes.PIG);
        graphics = empty(GuiGraphicsExtractor.class);
        put(Minecraft.getInstance(),"textureManager",empty(Labels.class));
        put(graphics,"minecraft",Minecraft.getInstance());
        put(graphics,"pose",new Matrix3x2fStack(16));
        smithing = new SmithingScreen(null,empty(Inventory.class),net.minecraft.network.chat.Component.empty());
        var ctor = Class.forName(GuiGraphicsExtractor.class.getName()+"$ScissorStack").getDeclaredConstructor(ScreenRectangle.class);
        ctor.setAccessible(true);
        put(graphics,"scissorStack",ctor.newInstance(new ScreenRectangle(0,0,320,240)));
        capture = empty(Capture.class);
        entity = new GuiEntityRenderer(dispatcher);
        book = new GuiBookModelRenderer();
        skinRenderer = new GuiSkinRenderer();
        var sprite = sprite(.25f,.5f,.625f,.75f);
        banner = new GuiBannerResultRenderer(id -> sprite);
        Files.createDirectories(Path.of(args[0]).toAbsolutePath().getParent());
        try (var file = Files.newBufferedWriter(Path.of(args[0]))) {
            out = file;
            for (int scale=1; scale<=4; ++scale) {
                fixtures(scale);
                flat(scale);
            }
            panorama();
            file.write("end\t"+cases+"\t"+draws+"\t"+vertices+"\t"+guiCases+"\t"+cubes+"\t"+spins+"\n");
        }
        System.out.printf("그림 %d, 제출 %d, 정점 %d, GUI %d, 큐브 %d, 회전 %d%n",cases,draws,vertices,guiCases,cubes,spins);
        System.exit(0);
    }
}
