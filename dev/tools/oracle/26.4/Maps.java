import java.io.*;
import java.nio.file.*;
import java.util.*;
import net.minecraft.client.Minecraft;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.world.level.saveddata.maps.*;
import net.minecraft.world.level.material.MapColor;
import com.mojang.blaze3d.vertex.*;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.state.gui.GuiRenderState;
import net.minecraft.client.renderer.state.level.FirstPersonHandsAndItemsRenderState;
import net.minecraft.client.renderer.state.level.PlayerRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.MapTextureManager;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.data.AtlasIds;
import net.minecraft.network.chat.Component;
import net.minecraft.network.protocol.game.ClientboundMapItemDataPacket;
import net.minecraft.world.level.saveddata.maps.MapItemSavedData.MapPatch;
import net.minecraft.client.Camera;
import net.minecraft.client.CameraType;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.entity.player.AvatarRenderer;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.entity.Avatar;
import net.minecraft.world.entity.EntityType;
import net.minecraft.world.entity.HumanoidArm;
import net.minecraft.world.entity.LivingEntity;
import net.minecraft.world.entity.Pose;
import net.minecraft.world.entity.ai.attributes.Attributes;
import net.minecraft.world.entity.ai.attributes.DefaultAttributes;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import net.minecraft.world.item.component.SwingAnimation;
import net.minecraft.world.level.EmptyBlockGetter;
import net.minecraft.world.level.block.AbstractBedBlock;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.ScaffoldingBlock;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.phys.shapes.CollisionContext;
import net.minecraft.world.phys.shapes.VoxelShape;
import net.minecraft.client.renderer.StagedVertexBuffer;
import net.minecraft.client.renderer.debug.ChunkBorderRenderer;
import net.minecraft.client.renderer.debug.EntityHitboxDebugRenderer;
import net.minecraft.client.renderer.feature.GizmoFeatureRenderer;
import net.minecraft.client.renderer.feature.RenderTypeFeatureRenderer;
import net.minecraft.client.renderer.gizmos.DrawableGizmoPrimitives;
import net.minecraft.client.renderer.rendertype.RenderTypes;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import net.minecraft.gizmos.Gizmos;
import net.minecraft.gizmos.SimpleGizmoCollector;

// MCV=26.4 dev/tools/oracle.sh Maps build/maps [--generate]   (C++ 표는 versions/26.4/build/gen_src 에 쓰고, --generate 없이 돌리면 그것과 견준다)
public class Maps {
    // Camera.update 가 정하는 것. 26.4 는 벽을 피할 때 화면 모서리까지의 거리를 본다. 보통 화면(70도)에서는 .1 보다 작아 26.3 과 같은 .1 이 된다
    static void lens(Camera camera) throws Exception {
        Physics.option(Physics.mc.options,"fov",70);
        Physics.set(Camera.class,camera,"fov",70f);
        ((net.minecraft.client.renderer.Projection)Fonts.field(Camera.class,"projection").get(camera)).setupPerspective(.05f,1024,70,854,480);
    }
    public static void main(String[] args) throws Exception {
        var dir = Path.of(args[0]);
        Files.createDirectories(dir);
        Physics.setup();
        mapTables(args.length > 1 && args[1].equals("--generate"));
        cameraTables(args.length > 1 && args[1].equals("--generate"));
        cameraCases(dir.resolve("camera.bin"));
        cameraRemote(dir.resolve("camera_remote.bin"));
        gizmos(dir.resolve("gizmos.bin"), args.length > 1 && args[1].equals("--generate"));
        glowOracle(dir.resolve("glow.bin"));
        mapCases(dir.resolve("maps.bin"));
    }
    static void glowOracle(Path path) throws Exception {
        var renderer = Physics.empty(net.minecraft.client.renderer.entity.DisplayRenderer.TextDisplayRenderer.class);
        Physics.set(renderer.getClass(), renderer, "font", Physics.empty(net.minecraft.client.gui.Font.class));
        var state = new net.minecraft.client.renderer.entity.state.TextDisplayEntityRenderState();
        state.outlineColor = 0xff123456;
        state.textRenderState = new net.minecraft.world.entity.Display.TextDisplay.TextRenderState(
            net.minecraft.network.chat.Component.literal("x"), 20, f -> 255, f -> 0x40000000, (byte)1);
        var line = new net.minecraft.world.entity.Display.TextDisplay.CachedLine(net.minecraft.util.FormattedCharSequence.EMPTY, 6);
        state.cachedInfo = new net.minecraft.world.entity.Display.TextDisplay.CachedInfo(List.of(line), 6);
        var cls = net.minecraft.client.renderer.SubmitNodeCollector.class;
        List<String> calls = new ArrayList<>();
        var collector = cls.cast(java.lang.reflect.Proxy.newProxyInstance(cls.getClassLoader(), new Class<?>[]{cls}, (proxy, method, args) -> {
            calls.add(method.getName());
            if (method.getName().equals("submitText") && (int)args[9] != 0) throw new AssertionError("글자 테두리");
            return null;
        }));
        renderer.submitInner(state, new com.mojang.blaze3d.vertex.PoseStack(), collector, 15728880, .25f);
        if (!calls.equals(List.of("submitTextBackground","submitText"))) throw new AssertionError(calls);
        var atlas = net.minecraft.resources.Identifier.withDefaultNamespace("textures/atlas/blocks.png");
        var sources = List.of(RenderTypes.itemCutout(atlas), RenderTypes.itemTranslucent(atlas), RenderTypes.itemCutout(atlas),
            net.minecraft.client.renderer.Sheets.translucentBlockItemSheet(), RenderTypes.entityCutout(atlas),
            RenderTypes.entitySolidGlint(atlas), RenderTypes.endPortal());
        if (RenderTypes.bannerPattern(atlas).outline().isPresent()) throw new AssertionError("깃발 무늬");
        var pose = new com.mojang.blaze3d.vertex.PoseStack();
        pose.translate(3.5f, -9.25f, 7f);
        var tint = new com.mojang.blaze3d.vertex.QuadInstance();
        tint.setColor(net.minecraft.util.ARGB.opaque(0x123456));
        try (var out = new DataOutputStream(Files.newOutputStream(path))) {
            for (int i=0; i<sources.size(); i++) {
                var source = sources.get(i);
                var rt = source.outline().orElseThrow();
                String name = OldNames.pipeline(rt);
                out.writeByte(name.length());
                out.writeBytes(name);
                try (var buf = new com.mojang.blaze3d.vertex.ByteBufferBuilder(1024)) {
                    var sink = new com.mojang.blaze3d.vertex.BufferBuilder(buf, rt.primitiveTopology(), rt.format());
                    for (int layer=0; layer<(i==2 ? 2 : 1); layer++) {
                        var p = new org.joml.Vector3f[4];
                        long[] uv = new long[4];
                        for (int j=0; j<4; j++) {
                            p[j] = new org.joml.Vector3f(j & 1, j >> 1, layer);
                            uv[j] = i==6 ? 0 : net.minecraft.client.model.geom.builders.UVPair.pack(.125f*j, .75f-.25f*j);
                        }
                        var material = new net.minecraft.client.resources.model.geometry.BakedQuad.MaterialInfo(null, null, source, null, null, 1, null, 3);
                        sink.putBakedQuad(pose.last(), new net.minecraft.client.resources.model.geometry.BakedQuad(
                            p[0],p[1],p[2],p[3],uv[0],uv[1],uv[2],uv[3],Direction.SOUTH,material), tint);
                    }
                    try (var mesh = sink.build()) {
                        byte[] bytes = new byte[mesh.vertexBuffer().remaining()];
                        mesh.vertexBuffer().get(bytes);
                        out.writeInt(bytes.length);
                        out.write(bytes);
                    }
                }
            }
        }
    }
    static void mapTables(boolean generate) throws Exception {
        var b = new StringBuilder("// dev/tools/oracle.sh Maps build/maps --generate\n#include \"maps.h\"\n\nnamespace mc {\n");
        b.append("const std::array<std::uint32_t, 256> Maps::rgba = {\n");
        for (int i=0; i<256; i++) {
            int c = net.minecraft.util.ARGB.toABGR(MapColor.getColorFromPackedId(i));
            if (i%8 == 0) b.append("    ");
            b.append(String.format("0x%08x,", c)).append(i%8 == 7 ? "\n" : " ");
        }
        b.append("};\n\nconst Maps::Icon Maps::icons[] = {\n");
        var types = BuiltInRegistries.MAP_DECORATION_TYPE;
        for (int i=0; i<types.size(); i++) {
            var type = types.byId(i);
            b.append("    {\"").append(type.assetId()).append("\", ").append(type.showOnItemFrame()).append("},\n");
        }
        b.append("};\nconst int Maps::iconCount = int(std::size(icons));\n}  // namespace mc\n");
        Path path = Path.of("build/gen_src/maps_tables.cpp");
        if (generate) Files.writeString(path, b);
        else if (!Files.readString(path).equals(b.toString())) throw new AssertionError("지도 색·장식 표 불일치");
    }
    // 지도와 장식, 글자 렌더링은 실제 정점 버퍼까지 진행한다.
    static final class MapDraw {
        final ByteArrayOutputStream surface = new ByteArrayOutputStream(), text = new ByteArrayOutputStream();
        final float[] matrix = new float[16];
        final SubmitNodeCollector collector = Fonts.fake(SubmitNodeCollector.class, (proxy, method, a) -> {
            if (method.getName().equals("order")) {
                if ((int)a[0] != 1) throw new AssertionError(a[0]);
                return proxy;
            }
            var pose = ((PoseStack)a[0]).last();
            switch (method.getName()) {
                case "submitCustomGeometry" -> {
                    if (surface.size() == 0) pose.pose().get(matrix);
                    var rt = (net.minecraft.client.renderer.rendertype.RenderType)a[1];
                    if (!OldNames.pipeline(rt).equals("text") || rt.sortOnUpload()) throw new AssertionError(rt);
                    var buffer = new BufferBuilder(Fonts.memory,rt.primitiveTopology(),rt.format());
                    ((SubmitNodeCollector.CustomGeometryRenderer)a[2]).render(pose,buffer);
                    append(surface,buffer);
                }
                case "submitText" -> {
                    var label = Fonts.font.prepareText((net.minecraft.util.FormattedCharSequence)a[3],
                        (float)a[1],(float)a[2],(int)a[7],(boolean)a[4],false,(int)a[8]);
                    label.visit(new net.minecraft.client.gui.Font.GlyphVisitor() {
                        public void acceptRenderable(net.minecraft.client.gui.font.TextRenderable glyph) {
                            var rt = glyph.renderType((net.minecraft.client.gui.Font.DisplayMode)a[5]);
                            var buffer = new BufferBuilder(Fonts.memory,rt.primitiveTopology(),rt.format());
                            glyph.render(pose.pose(),buffer,(int)a[6],false);
                            append(text,buffer);
                        }
                    });
                }
                default -> throw new AssertionError(method);
            }
            return null;
        });
        static void append(ByteArrayOutputStream to, BufferBuilder b) {
            try (var mesh = b.buildOrThrow()) {
                byte[] bytes = new byte[mesh.vertexBuffer().remaining()];
                mesh.vertexBuffer().get(bytes);
                to.writeBytes(bytes);
            }
        }
        void write(DataOutputStream out) throws IOException {
            for (var buffer : List.of(surface,text)) {
                out.writeInt(buffer.size());
                buffer.writeTo(out);
                buffer.reset();
            }
        }
    }
    static void mapDraws(DataOutputStream out, MapRenderer maps, MapId id, MapItemSavedData data) throws Exception {
        var draw = new MapDraw();
        var frames = Physics.empty(net.minecraft.client.renderer.entity.ItemFrameRenderer.class);
        Physics.set(frames.getClass(),frames,"mapRenderer",maps);
        var frame = new net.minecraft.client.renderer.entity.state.ItemFrameRenderState();
        frame.mapId = id;
        frame.lightCoords = 0xb00030;
        maps.extractRenderState(id,data,frame.mapRenderState);
        for (int i=0; i<12; i++) {
            frame.direction = Direction.values()[i%6];
            frame.rotation = i%8;
            frame.isGlowFrame = (i&1)!=0;
            frame.isInvisible = (i&2)!=0;
            var pose = new PoseStack();
            var off = frames.getRenderOffset(frame);
            pose.translate(2.75+off.x(),-3.125+off.y(),.75+off.z());
            frames.submit(frame,pose,draw.collector,new CameraRenderState());
            for (float f : draw.matrix) out.writeFloat(f);
            draw.write(out);
        }
        var player = new PlayerRenderState();
        player.avatarRenderState = new net.minecraft.client.renderer.entity.state.AvatarRenderState();
        player.avatarRenderState.isInvisible = true;
        var hands = new FirstPersonHandsAndItemsRenderState();
        hands.hasMainHandMapData = true;
        maps.extractRenderState(id,data,hands.mainHandMapRenderState);
        var method = FirstPersonHandsAndItemsRenderer.class.getDeclaredMethod("submitTwoHandedMap",PoseStack.class,
            SubmitNodeCollector.class,int.class,float.class,float.class,float.class,PlayerRenderState.class,FirstPersonHandsAndItemsRenderState.class);
        method.setAccessible(true);
        method.invoke(new FirstPersonHandsAndItemsRenderer(Minecraft.getInstance()),new PoseStack(),draw.collector,
            frame.lightCoords,33f,0f,0f,player,hands);
        draw.write(out);
        for (float scale : new float[]{.226f,.34f,.45f}) {
            var state = new GuiRenderState();
            var gui = new net.minecraft.client.gui.GuiGraphicsExtractor(Minecraft.getInstance(),state,0,0);
            gui.pose().translate(71,17).scale(scale,scale);
            gui.map(frame.mapRenderState);
            state.forEachElement(e -> {
                var p = e.pipeline();
                var b = new BufferBuilder(Fonts.memory,com.mojang.renderpearl.api.pipeline.PrimitiveTopology.QUADS,p.pipeline().getVertexFormatBinding(0));
                e.buildVertices(b);
                MapDraw.append(draw.surface,b);
            }, GuiRenderState.TraverseRange.ALL);
            state.forEachText(t -> t.ensurePrepared().visit(new net.minecraft.client.gui.Font.GlyphVisitor() {
                public void acceptRenderable(net.minecraft.client.gui.font.TextRenderable glyph) {
                    var e = new net.minecraft.client.renderer.state.gui.GlyphRenderState(t.pose,glyph,t.scissor);
                    var b = new BufferBuilder(Fonts.memory,com.mojang.renderpearl.api.pipeline.PrimitiveTopology.QUADS,e.pipeline().pipeline().getVertexFormatBinding(0));
                    e.buildVertices(b);
                    MapDraw.append(draw.text,b);
                }
            }));
            draw.write(out);
        }
    }
    static void mapCases(Path path) throws Exception {
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        var pack = Fonts.openPack("vanilla", Path.of("dev/ref/vanilla"));
        try (var resources = new net.minecraft.server.packs.resources.MultiPackResourceManager(net.minecraft.server.packs.PackType.CLIENT_RESOURCES,pack);
             var out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(path)));
             var textures = new TextureManager(resources);
             var atlases = new AtlasManager(textures,0);
             var manager = new MapTextureManager(textures)) {
            Fonts.loadFonts(resources,false,false);
            var mc = Minecraft.getInstance();
            Physics.option(mc.options,"textureFiltering",net.minecraft.client.TextureFilteringMethod.NONE);
            Physics.set(Minecraft.class,mc,"font",Fonts.font);
            Physics.set(Minecraft.class,mc,"textureManager",textures);
            Physics.set(Minecraft.class,mc,"atlasManager",atlases);
            var window = Physics.empty(com.mojang.blaze3d.platform.Window.class);
            Physics.set(Minecraft.class,mc,"window",window);
            Physics.set(window.getClass(),window,"framebufferWidth",854);
            Physics.set(window.getClass(),window,"framebufferHeight",480);
            window.setGuiScale(1);
            var p = new SpriteLoader(Sheets.MAP_DECORATIONS_SHEET,16384).loadAndStitch(resources,AtlasIds.MAP_DECORATIONS,0,Runnable::run,Set.of()).join();
            p.readyForUpload().join();
            var atlas = atlases.getAtlasOrThrow(AtlasIds.MAP_DECORATIONS);
            Physics.set(TextureAtlas.class,atlas,"texturesByName",p.regions());
            Physics.set(TextureAtlas.class,atlas,"missingSprite",p.regions().get(MissingTextureAtlasSprite.getLocation()));
            Fonts.texture(textures,atlas,new Fonts.View(new Fonts.Page("atlas",com.mojang.renderpearl.api.GpuFormat.RGBA8_UNORM,1,1)));
            var maps = new MapRenderer(atlases,manager);
            Physics.set(Minecraft.class,mc,"mapRenderer",maps);
            var reg = net.minecraft.core.RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY);
            var markers = new ArrayList<MapDecoration>();
            var types = BuiltInRegistries.MAP_DECORATION_TYPE;
            for (int i=0; i<types.size(); i++) {
                Component label = switch (i) {
                    case 0 -> Component.literal("Here");
                    case 8 -> Component.literal("ABC").withStyle(net.minecraft.ChatFormatting.BOLD);
                    case 25 -> Component.literal("Ruins and towers").withStyle(net.minecraft.ChatFormatting.RED);
                    default -> null;
                };
                markers.add(new MapDecoration(types.wrapAsHolder(types.byId(i)), (byte)(i*27-128), (byte)(127-i*53), (byte)(i*5), Optional.ofNullable(label)));
            }
            byte[] all = new byte[128*128];
            for (int i=0; i<all.length; i++) all[i]=(byte)i;
            var id = new MapId(321);
            var data = MapItemSavedData.createForClient((byte)3,true,net.minecraft.world.level.Level.OVERWORLD);
            var random = new Random(123);
            out.writeInt(12);
            for (int i=0; i<12; i++) {
                int w = random.nextInt(32)+1, h = random.nextInt(32)+1;
                byte[] rect = new byte[w*h];
                random.nextBytes(rect);
                MapPatch patch = switch (i) {
                    case 0,1 -> new MapPatch(0,0,128,128,all);
                    case 2,3,5 -> null;
                    case 4 -> new MapPatch(127,127,1,1,new byte[]{99});
                    default -> new MapPatch(random.nextInt(129-w),random.nextInt(129-h),w,h,rect);
                };
                List<MapDecoration> list = switch (i) { case 0,1,5 -> markers; case 3 -> List.of(); default -> null; };
                var packet = new ClientboundMapItemDataPacket(id,(byte)(i==0?3:1),i==0,list,patch);
                var buf = new net.minecraft.network.RegistryFriendlyByteBuf(io.netty.buffer.Unpooled.buffer(),reg);
                ClientboundMapItemDataPacket.STREAM_CODEC.encode(buf,packet);
                var bytes = new byte[buf.readableBytes()];
                buf.getBytes(0,bytes);
                out.writeInt(bytes.length);
                out.write(bytes);
                ClientboundMapItemDataPacket.STREAM_CODEC.decode(buf).applyToMap(data);
                buf.release();
                manager.update(id,data);
                var key = manager.prepareMapTexture(id,data);
                out.write(((Fonts.Page)textures.getTexture(key).textureView().texture()).data);
                out.writeByte(data.scale);
                out.writeBoolean(data.locked);
                out.writeInt((int)java.util.stream.StreamSupport.stream(data.getDecorations().spliterator(),false).count());
                if (i==0) mapDraws(out,maps,id,data);
            }
            for (var sprite : p.regions().values()) sprite.contents().close();
            Fonts.fonts.close();
        } finally {
            Physics.set(Minecraft.class,null,"instance",Physics.mc);
        }
    }
    // 충돌 모양과 다른 VISUAL만 표에 넣는다. 침대의 머리 방향과 엔티티별 기본 거리도 원본에서 읽는다.
    @SuppressWarnings("unchecked")
    static void cameraTables(boolean generate) throws Exception {
        var level = EmptyBlockGetter.INSTANCE;
        var pos = BlockPos.ZERO;
        var context = CollisionContext.empty();
        int[] flags = new int[Block.BLOCK_STATE_REGISTRY.size()];
        for (BlockState s : Block.BLOCK_STATE_REGISTRY) {
            VoxelShape v = s.getVisualShape(level, pos, context);
            int kind = 0;
            if (s.getBlock() instanceof ScaffoldingBlock) {
                var low = s.getVisualShape(level, pos, CollisionContext.positionContext(.5));
                kind = low.isEmpty() ? 4 : 5;
            } else if (!v.toAabbs().equals(s.getCollisionShape(level, pos, context).toAabbs())) {
                if (v.isEmpty()) kind = 1;
                else if (v.toAabbs().equals(net.minecraft.world.phys.shapes.Shapes.block().toAabbs())) kind = 2;
                else if (v.toAabbs().equals(s.getShape(level, pos, context).toAabbs())) kind = 3;
                else throw new AssertionError(s);
            }
            if (s.getBlock() instanceof AbstractBedBlock) kind |= s.getValue(AbstractBedBlock.FACING).get3DDataValue() << 4;
            flags[Block.getId(s)] = kind;
        }
        var b = new StringBuilder("// dev/tools/oracle.sh Maps build/maps --generate\n#include <array>\n\nnamespace mc::camera_data {\n");
        b.append("int shape(int state) {\n    static const auto kinds = [] {\n        std::array<unsigned char, ").append(flags.length).append("> a{};\n");
        for (int i=0,j; i<flags.length; i=j) {
            for (j=i+1; j<flags.length && flags[i]==flags[j]; ++j) {}
            if (flags[i]!=0) b.append("        for (int i = ").append(i).append("; i < ").append(j).append("; ++i) a[i] = ").append(flags[i]).append(";\n");
        }
        b.append("        return a;\n    }();\n    return kinds[state];\n}\n\nfloat distance(int type) {\n    switch (type) {\n");
        float normal = (float)Attributes.CAMERA_DISTANCE.value().getDefaultValue();
        for (var type : BuiltInRegistries.ENTITY_TYPE) if (DefaultAttributes.hasSupplier(type)) {
            float value = (float)DefaultAttributes.getSupplier((EntityType<? extends LivingEntity>)type).getValue(Attributes.CAMERA_DISTANCE);
            if (value != normal) b.append("        case ").append(BuiltInRegistries.ENTITY_TYPE.getId(type)).append(": return ").append(value).append("f;\n");
        }
        b.append("        default: return ").append(normal).append("f;\n    }\n}\n}  // namespace mc::camera_data\n");
        Path path = Path.of("build/gen_src/third_person_shapes.cpp");
        if (generate) Files.writeString(path, b);
        else if (!Files.readString(path).equals(b.toString())) throw new AssertionError("VISUAL 표 불일치");
    }
    static void cameraRemote(Path path) throws Exception {
        var w = Physics.world();
        var mount = new Physics.Player(Physics.mc,w,Physics.wire);
        Physics.mc.player = mount;
        var remote = new net.minecraft.client.player.RemotePlayer(w,new com.mojang.authlib.GameProfile(new UUID(2,4),"remote")) {
            @Override public net.minecraft.world.level.GameType gameMode() { return net.minecraft.world.level.GameType.SURVIVAL; }
        };
        var item = new net.minecraft.world.entity.item.ItemEntity(w,0,0,0,new ItemStack(Items.STONE));
        remote.getAttribute(Attributes.SCALE).setBaseValue(.625);
        remote.getAttribute(Attributes.CAMERA_DISTANCE).setBaseValue(5.25);
        remote.setPose(Pose.CROUCHING);
        remote.refreshDimensions();
        mount.getAttribute(Attributes.SCALE).setBaseValue(1.75);
        var camera = new Camera();
        Physics.set(Camera.class,camera,"attributeProbe",new net.minecraft.world.attribute.EnvironmentAttributeProbe() {
            @Override public void tick(net.minecraft.world.level.Level level,net.minecraft.world.phys.Vec3 pos) {}
        });
        camera.setLevel(w);
        lens(camera);
        var align = Camera.class.getDeclaredMethod("alignWithEntity",float.class);
        var move = Camera.class.getDeclaredMethod("move",float.class,float.class,float.class);
        align.setAccessible(true); move.setAccessible(true);
        try (var out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(path)))) {
            out.writeInt(20);
            for (int i=0;i<20;++i) {
                boolean riding = i%4==1 || i%4==2;
                float range = i%4==1 ? 6.5f : .5f;
                mount.getAttribute(Attributes.CAMERA_DISTANCE).setBaseValue(range);
                Physics.set(net.minecraft.world.entity.Entity.class,remote,"vehicle",riding?mount:null);
                net.minecraft.world.entity.Entity e = i%4==3 ? item : remote;
                e.setPos(-135.5,82.25,100.375);
                e.xo=-135; e.yo=82; e.zo=99.625;
                e.setXRot(i*7.5f-60); e.xRotO=-12;
                e.setYRot(198.25f); e.yRotO=174;
                remote.yHeadRotO=162; remote.yHeadRot=-160+i*12.5f;
                camera.setEntity(e);
                camera.tick();
                out.writeBoolean(e==item);
                out.writeBoolean(riding);
                out.writeFloat(range);
                out.writeFloat(e.getXRot()); out.writeFloat(remote.yHeadRot);
                for (float partial : new float[]{0,.3f,1}) for (var type : CameraType.values()) {
                    Physics.mc.options.setCameraType(type);
                    align.invoke(camera,partial);
                    Physics.vec(out,camera.position());
                    out.writeFloat(camera.yRot()); out.writeFloat(camera.xRot());
                    move.invoke(camera,.125f,-.75f,.5f);
                    Physics.vec(out,camera.position());
                }
            }
        }
    }

    static void cameraCases(Path path) throws Exception {
        var mc = Physics.mc;
        var world = Physics.world();
        var p = new Physics.Player(mc, world, Physics.wire) {
            @Override public net.minecraft.world.scores.PlayerTeam getTeam() { return null; }
        };
        mc.player = p;
        var renderer = Physics.empty(GameRenderer.class);
        Physics.set(GameRenderer.class, renderer, "mainCamera", new Camera()); // FOV 계산은 별도
        Physics.set(Minecraft.class,mc,"gameRenderer",renderer);
        var c = new Camera();
        // 카메라 시험용 월드에는 바이옴이 없다.
        Physics.set(Camera.class,c,"attributeProbe",new net.minecraft.world.attribute.EnvironmentAttributeProbe() {
            @Override public void tick(net.minecraft.world.level.Level w,net.minecraft.world.phys.Vec3 pos) {}
        });
        c.setLevel(world);
        lens(c);
        c.setEntity(p);
        var align = Camera.class.getDeclaredMethod("alignWithEntity",float.class);
        var swim = LivingEntity.class.getDeclaredMethod("updateSwimAmount");
        var swingField = LivingEntity.class.getDeclaredField("swingState");
        var arm = AvatarRenderer.class.getDeclaredMethod("getArmPose",Avatar.class,HumanoidArm.class);
        align.setAccessible(true); swim.setAccessible(true); swingField.setAccessible(true); arm.setAccessible(true);
        var swing = (LivingEntity.SwingState)swingField.get(p);
        var glass = BuiltInRegistries.BLOCK.getValue(net.minecraft.resources.Identifier.withDefaultNamespace("white_stained_glass"));
        var redBed = BuiltInRegistries.BLOCK.getValue(net.minecraft.resources.Identifier.withDefaultNamespace("red_bed"));
        var walls = List.of(Blocks.AIR,Blocks.STONE,Blocks.GLASS,Blocks.IRON_BARS,glass,
            Blocks.OAK_SLAB,Blocks.OAK_FENCE,Blocks.SNOW,Blocks.SOUL_SAND,Blocks.MUD,Blocks.SCAFFOLDING,Blocks.POWDER_SNOW,
            Blocks.OAK_STAIRS,Blocks.WATER,Blocks.BAMBOO,Blocks.COBBLESTONE_WALL);
        var bed = new BlockPos(8,4,8);
        var dirs = new Direction[]{Direction.NORTH,Direction.SOUTH,Direction.EAST,Direction.WEST};
        var rand = new Random(1738);
        int count = walls.size()*8 + 4;
        try (var out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(path)))) {
            out.writeInt(count);
            for (int i=0; i<count; i++) {
                var wall = walls.get(i/8%walls.size()).defaultBlockState();
                var mattress = redBed.defaultBlockState().setValue(AbstractBedBlock.FACING,dirs[i%4]);
                Pose pose = i >= count-4 ? Pose.SLEEPING : switch(i/4%8) {
                    case 1 -> Pose.CROUCHING;
                    case 2,3 -> Pose.SWIMMING;
                    case 5 -> Pose.FALL_FLYING;
                    case 6 -> Pose.SPIN_ATTACK;
                    default -> Pose.STANDING;
                };
                world.blocks.clear();
                for (int x=2; x<15; ++x) for (int y=1; y<11; ++y) for (int z : new int[]{6,10})
                    world.blocks.put(BlockPos.asLong(x,y,z),wall);
                if (pose == Pose.SLEEPING) {
                    world.blocks.put(bed.asLong(),mattress);
                    p.setSleepingPos(bed);
                }
                float scale = new float[]{1,.5f,1.375f,2}[i%4];
                float distance = i%8 == 5 ? 0 : (i%8 == 7 ? 7.25f : 4);
                p.getAttribute(Attributes.SCALE).setBaseValue(scale);
                p.getAttribute(Attributes.CAMERA_DISTANCE).setBaseValue(distance);
                swim.invoke(p); // 이번 틱의 자세는 이동이 끝나야 정해진다
                p.setPose(pose);
                p.refreshDimensions();
                p.setPos(8.5+rand.nextDouble()*.5,4+rand.nextDouble()*.25,8.5);
                p.xo=8.375; p.yo=4; p.zo=8.6;
                p.yRotO= i%4==0 ? 179 : 0;
                p.xRotO= 0;
                p.setYRot(i%4==0 ? -179 : rand.nextFloat()*72-36);
                p.setXRot(rand.nextFloat()*70-35);
                p.setDeltaMovement(.125,-.03125*(i%5),.3125);
                p.setInvisible(i%7==0);
                p.spin(pose == Pose.SPIN_ATTACK);
                Physics.set(net.minecraft.client.player.LocalPlayer.class,p,"crouching",pose==Pose.CROUCHING);
                if (pose==Pose.FALL_FLYING) p.startFallFlying();
                else if (p.isFallFlying()) p.stopFallFlying();
                p.elytraAnimationState.tick();
                boolean hit = i%13==0 || i%13==2;
                if (hit) swing.startIfAble(i%2==0 ? InteractionHand.MAIN_HAND : InteractionHand.OFF_HAND,SwingAnimation.DEFAULT,6);
                swing.tick();
                int use = i/8%4;
                if (i%8==0) {
                    if (p.isUsingItem()) p.stopUsingItem();
                    p.setItemInHand(InteractionHand.MAIN_HAND, switch(use) {
                        case 1 -> new ItemStack(Items.BOW); case 3 -> new ItemStack(Items.SPYGLASS); default -> ItemStack.EMPTY;
                    });
                    p.setItemInHand(InteractionHand.OFF_HAND,use==2 ? new ItemStack(Items.SHIELD) : ItemStack.EMPTY);
                    if (use!=0) p.startUsingItem(use==2 ? InteractionHand.OFF_HAND : InteractionHand.MAIN_HAND);
                }
                if (p.isUsingItem()) Physics.set(LivingEntity.class,p,"useItemRemaining",p.getUseItemRemainingTicks()-1);
                c.tick();
                out.writeInt(Block.getId(wall)); out.writeInt(Block.getId(mattress));
                out.writeInt(pose.id()); out.writeFloat(scale); out.writeFloat(distance);
                Physics.vec(out,p.position()); Physics.vec(out,p.getDeltaMovement());
                out.writeFloat(p.yRotO); out.writeFloat(p.getYRot()); out.writeFloat(p.getXRot());
                out.writeBoolean(p.isInvisible()); out.writeBoolean(hit); out.writeInt(use);
                out.writeFloat(p.getBbWidth()); out.writeFloat(p.getBbHeight()); out.writeFloat(p.getEyeHeight());
                out.writeBoolean(p.isInvisibleTo(p)); out.writeBoolean(p.isVisuallySwimming()); out.writeBoolean(p.isFallFlying());
                out.writeBoolean(p.isAutoSpinAttack()); out.writeBoolean(p.isCrouching());
                out.writeUTF(arm.invoke(null,p,HumanoidArm.RIGHT).toString());
                out.writeUTF(arm.invoke(null,p,HumanoidArm.LEFT).toString());
                for (float partial : new float[]{0,.17f,.5f,1}) {
                    out.writeFloat(partial);
                    for (var kind : CameraType.values()) {
                        mc.options.setCameraType(kind);
                        align.invoke(c,partial);
                        Physics.vec(out,c.position());
                        out.writeFloat(c.yRot()); out.writeFloat(c.xRot());
                        out.writeBoolean(p.shouldRender(c.position().x,c.position().y,c.position().z));
                    }
                    out.writeFloat(p.getSwimAmount(partial)); out.writeFloat(p.getSwingAnimation(partial));
                    out.writeFloat(p.getTicksUsingItem(partial));
                    out.writeFloat(p.elytraAnimationState.getRotX(partial));
                    out.writeFloat(p.elytraAnimationState.getRotY(partial));
                    out.writeFloat(p.elytraAnimationState.getRotZ(partial));
                }
            }
        }
    }
    // 준비된 그룹에 실제 BufferBuilder를 넣어 GPU 없는 상태에서도 클리핑과 정점 복제까지 검사한다.
    static class GizmoBuffer extends StagedVertexBuffer {
        com.mojang.blaze3d.vertex.BufferBuilder target;
        GizmoBuffer() { super(() -> "probe", 32); }
        @Override public com.mojang.blaze3d.vertex.VertexConsumer getVertexBuilder(StagedVertexBuffer.Draw draw) { return target; }
    }
    static Object gizmoField(Object instance, String name) throws Exception {
        var field = instance.getClass().getDeclaredField(name);
        field.setAccessible(true);
        return field.get(instance);
    }
    static void gizmoVertices(DataOutput out, DrawableGizmoPrimitives.Group shapes, CameraRenderState cam, boolean points) throws Exception {
        var rt = points ? RenderTypes.debugPoint() : shapes.opaque() ? RenderTypes.lines() : RenderTypes.linesTranslucentNoDepthWrite();
        var renderer = new GizmoFeatureRenderer();
        var groupType = Class.forName(RenderTypeFeatureRenderer.class.getName() + "$Group");
        var group = Physics.empty(groupType);
        try (var stage = new GizmoBuffer(); var bytes = new com.mojang.blaze3d.vertex.ByteBufferBuilder(131072)) {
            org.lwjgl.system.MemoryUtil.memSet(bytes.reserve(131072), 0, 131072);
            bytes.build().close();
            stage.target = new com.mojang.blaze3d.vertex.BufferBuilder(bytes, rt.primitiveTopology(), rt.format());
            Physics.set(groupType, group, "stagedBuffer", stage);
            Physics.set(groupType, group, "lastRenderType", rt);
            Physics.set(groupType, group, "lastDraw", stage.appendDraw(rt.format(), rt.primitiveTopology()));
            Physics.set(RenderTypeFeatureRenderer.class, renderer, "currentGroup", group);
            if (points) {
                var method = GizmoFeatureRenderer.class.getDeclaredMethod("buildPoints", List.class, CameraRenderState.class);
                method.setAccessible(true);
                method.invoke(renderer, shapes.points(), cam);
            } else {
                var method = GizmoFeatureRenderer.class.getDeclaredMethod("buildLines", List.class, CameraRenderState.class, org.joml.Matrix4fc.class, boolean.class);
                method.setAccessible(true);
                method.invoke(renderer, shapes.lines(), cam, cam.viewRotationMatrix, shapes.opaque());
            }
            try (var mesh = stage.target.build()) {
                byte[] data = mesh == null ? new byte[0] : new byte[mesh.vertexBuffer().remaining()];
                if (mesh != null) mesh.vertexBuffer().get(data);
                out.writeInt(data.length);
                out.write(data);
            }
        }
    }
    static int corner(net.minecraft.world.phys.AABB b, net.minecraft.world.phys.Vec3 p) {
        return (p.x == b.maxX ? 1 : 0) | (p.y == b.maxY ? 2 : 0) | (p.z == b.maxZ ? 4 : 0);
    }
    static void gizmoTables(SimpleGizmoCollector collector, boolean generate) throws Exception {
        var shapes = collector.getGizmos().stream().map(g -> g.gizmo()).toList();
        record Line(int color, float width) {}
        var lines = shapes.stream().filter(net.minecraft.gizmos.LineGizmo.class::isInstance)
            .map(net.minecraft.gizmos.LineGizmo.class::cast).map(g -> new Line(g.color(),g.width())).distinct().toList();
        var boxes = shapes.stream().filter(net.minecraft.gizmos.CuboidGizmo.class::isInstance)
            .map(net.minecraft.gizmos.CuboidGizmo.class::cast).toList();
        var point = shapes.stream().filter(net.minecraft.gizmos.PointGizmo.class::isInstance)
            .map(net.minecraft.gizmos.PointGizmo.class::cast).findFirst().orElseThrow();
        var arrow = shapes.stream().filter(net.minecraft.gizmos.ArrowGizmo.class::isInstance)
            .map(net.minecraft.gizmos.ArrowGizmo.class::cast).findFirst().orElseThrow();
        if (lines.size() != 4 || boxes.size() != 15) throw new AssertionError("기즈모 모양 수");
        var b = new StringBuilder("// dev/tools/oracle.sh Maps build/maps --generate\n#include \"gizmos_data.h\"\n\nnamespace mc::gizmo_data {\n");
        java.util.function.BiConsumer<String,Line> stroke = (key, line) -> b.append(String.format(
            "const Stroke %s{0x%08xu, %sf};\n",key,net.minecraft.util.ARGB.toABGR(line.color()),line.width()));
        String[] grid = {"neighbor","grid","cell","major"};
        for (int i = 0; i < grid.length; i++) stroke.accept(grid[i],lines.get(i));
        // 구역 상자, 플레이어, 탑승점, 눈, 보트, 드래곤, 눈, 부위 8개 순서다.
        String[] labels = {"section","body","saddle","eyes",null,null,null,"dragon"};
        for (int i = 0; i < labels.length; i++) if (labels[i] != null) {
            var s = boxes.get(i).style();
            stroke.accept(labels[i],new Line(s.stroke(),s.strokeWidth()));
        }
        stroke.accept("dot",new Line(point.color(),point.size()));
        stroke.accept("arrow",new Line(arrow.color(),arrow.width()));
        b.append("const float eyePad = ").append((float)(boxes.get(3).aabb().getYsize()/2)).append("f, seatHeight = ")
            .append((float)boxes.get(2).aabb().getYsize()).append("f, nearPlane = ").append(-Camera.PROJECTION_Z_NEAR).append("f;\n");
        b.append("const float faceYaw[6] = {");
        for (int i = 0; i < 6; i++) {
            var d = Direction.from3DDataValue(i);
            b.append(d.getAxis().isHorizontal() ? d.get2DDataValue()*90 : 0).append(",");
        }
        b.append("};\nconst float partSize[8][2] = {");
        for (int i = 7; i < boxes.size(); i++) {
            var a = boxes.get(i).aabb();
            b.append("{").append((float)a.getXsize()).append("f,").append((float)a.getYsize()).append("f},");
        }
        b.append("};\nconst int edges[12][2] = {");
        var section = boxes.get(0);
        var primitives = new DrawableGizmoPrimitives();
        section.emit(primitives,1);
        var group = (DrawableGizmoPrimitives.Group)gizmoField(primitives, "opaque");
        for (var line : group.lines()) b.append("{").append(corner(section.aabb(),line.start())).append(",")
            .append(corner(section.aabb(),line.end())).append("},");
        b.append("};\n}  // namespace mc::gizmo_data\n");
        Path path = Path.of("build/gen_src/gizmos_data.cpp");
        if (generate) Files.writeString(path,b);
        else if (!Files.readString(path).equals(b.toString())) throw new AssertionError("기즈모 표 불일치");
    }
    static void gizmos(Path path, boolean generate) throws Exception {
        var mc = Physics.mc;
        var player = new Physics.Player(mc, Physics.world(), Physics.wire);
        var boat = new net.minecraft.world.entity.vehicle.boat.Boat(net.minecraft.world.entity.EntityTypes.OAK_BOAT, mc.level, () -> net.minecraft.world.item.Items.OAK_BOAT);
        var camera = new net.minecraft.client.Camera();
        camera.setEntity(player);
        var renderer = Physics.empty(net.minecraft.client.renderer.GameRenderer.class);
        Physics.set(net.minecraft.client.renderer.GameRenderer.class, renderer, "mainCamera", camera);
        Physics.set(Minecraft.class, mc, "gameRenderer", renderer);
        var hit = EntityHitboxDebugRenderer.class.getDeclaredMethod("showHitboxes", net.minecraft.world.entity.Entity.class, float.class, boolean.class);
        hit.setAccessible(true);
        float[] yaw = {0, 90, -90, 180, 38, -122.8f, 91, 44};
        try (var out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(path)))) {
            out.writeInt(yaw.length);
            for (int i = 0; i < yaw.length; i++) {
                float pitch = i < 4 ? 0 : i == 6 ? -90 : 19.25f, partial = i < 4 ? 1 : 0.375f;
                player.setPos(i == 7 ? 29999121.875 : -17.375 + i, 64.25, -0.75);
                player.setYRot(yaw[i]);
                player.setXRot(pitch);
                player.setOldPosAndRot(player.position().add(0.25, -0.5, 0.125), 17, -9);
                if (i == 4) {
                    Physics.set(net.minecraft.world.entity.Entity.class, player, "vehicle", boat);
                    Physics.set(net.minecraft.world.entity.Entity.class, boat, "passengers", com.google.common.collect.ImmutableList.of(player));
                }
                boat.setPos(player.position().add(0, 0.4125, 0));
                boat.setYRot(75);
                boat.setOldPosAndRot(boat.position().add(0.25,-0.5,0.125), -30, 0);
                var cam = new CameraRenderState();
                cam.pos = player.position().add(-0.125, 1.4, i == 5 ? 0.0 : 4.5);
                cam.viewRotationMatrix.rotationYXZ(0.1f * i, -0.035f * i, 0);
                Physics.vec(out, player.position());
                out.writeFloat(yaw[i]); out.writeFloat(pitch); out.writeFloat(partial);
                Physics.vec(out, cam.pos);
                for (float f : cam.viewRotationMatrix.get(new float[16])) out.writeFloat(f);
                var collector = new SimpleGizmoCollector();
                try (var scope = Gizmos.withCollector(collector)) {
                    new ChunkBorderRenderer(mc).emitGizmos(0, 0, 0, null, null, partial);
                    hit.invoke(new EntityHitboxDebugRenderer(mc), player, partial, false);
                    if (i >= 4) hit.invoke(new EntityHitboxDebugRenderer(mc), boat, partial, false);
                    if (i == 3 || i == 6) {
                        var dragon = new net.minecraft.world.entity.boss.enderdragon.EnderDragon(net.minecraft.world.entity.EntityTypes.ENDER_DRAGON, mc.level);
                        dragon.setSilent(true);
                        for (int k = 0; k < 20; k++) {
                            dragon.setOldPosAndRot();
                            dragon.setPos(player.position().add(0.125*k, 0.25*k, -12));
                            dragon.setYRot(13*k);
                            dragon.getRandom().setSeed(2); // 시험 월드에는 엔드 수정 검색용 청크가 없다.
                            dragon.aiStep();
                        }
                        dragon.yHeadRotO = 18;
                        dragon.setYHeadRot(32);
                        hit.invoke(new EntityHitboxDebugRenderer(mc), dragon, partial, false);
                    }
                }
                if (i == 6) gizmoTables(collector,generate);
                var standard = new DrawableGizmoPrimitives();
                var top = new DrawableGizmoPrimitives();
                for (var item : collector.drainGizmos()) item.gizmo().emit(item.isAlwaysOnTop() ? top : standard, 1);
                var opaque = (DrawableGizmoPrimitives.Group)gizmoField(standard, "opaque");
                gizmoVertices(out, opaque, cam, false);
                gizmoVertices(out, opaque, cam, true);
                gizmoVertices(out, (DrawableGizmoPrimitives.Group)gizmoField(standard, "translucent"), cam, false);
                gizmoVertices(out, (DrawableGizmoPrimitives.Group)gizmoField(top, "opaque"), cam, false);
            }
        }
    }
}
