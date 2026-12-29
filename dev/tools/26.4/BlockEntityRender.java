import com.mojang.blaze3d.vertex.*;
import com.mojang.math.Transformation;
import com.mojang.serialization.JsonOps;
import java.io.*;
import java.lang.reflect.*;
import java.nio.*;
import java.nio.file.*;
import java.util.*;
import java.util.function.Consumer;
import net.minecraft.world.item.Items;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.core.registries.Registries;
import net.minecraft.SharedConstants;
import net.minecraft.client.color.block.BlockColors;
import net.minecraft.client.model.Model;
import net.minecraft.client.model.geom.*;
import net.minecraft.client.renderer.SubmitNodeCollector;
import net.minecraft.client.renderer.block.*;
import net.minecraft.client.renderer.block.model.*;
import net.minecraft.client.renderer.blockentity.*;
import net.minecraft.client.renderer.blockentity.state.*;
import net.minecraft.client.renderer.entity.state.*;
import net.minecraft.client.renderer.feature.ModelFeatureRenderer.CrumblingOverlay;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.client.renderer.rendertype.*;
import net.minecraft.client.renderer.special.*;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.DefaultPlayerSkin;
import net.minecraft.client.resources.model.ModelBakery;
import net.minecraft.client.resources.model.sprite.*;
import net.minecraft.core.*;
import net.minecraft.core.component.DataComponents;
import net.minecraft.core.registries.*;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.world.item.*;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.entity.*;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.block.state.properties.*;
import org.joml.Matrix4f;
import org.joml.Matrix4fc;
import org.joml.Vector3fc;
import org.lwjgl.system.MemoryUtil;

// dev/tools/oracle.sh BlockEntityRender build/block_entities/oracle.tsv [data/block_entity_render.tsv]
@SuppressWarnings({"unchecked","rawtypes"})
public class BlockEntityRender implements InvocationHandler {
    static final int LIGHT = 0xb00060, OVERLAY = 0x30004;
    static final BlockPos POS = new BlockPos(4, 7, -2);
    static final CameraRenderState camera = new CameraRenderState();
    static BlockModel.BakingContext context;
    static HolderLookup.Provider registries;
    static Map<BlockState, BlockModel.Unbaked> builtins;
    static Map<BlockEntityType<?>, BlockEntityRenderer<?,?>> renderers;
    final int order;
    static int currentOrder;
    BlockEntityRender(int order) { this.order=order; }
    static SubmitNodeCollector collector(int order) {
        return (SubmitNodeCollector)Proxy.newProxyInstance(BlockEntityRender.class.getClassLoader(),
            new Class<?>[]{SubmitNodeCollector.class}, new BlockEntityRender(order));
    }
    static final SubmitNodeCollector nodes = collector(0);
    static BufferedWriter out;
    static int cases, draws, vertices;
    static final List<String> submitted = new ArrayList<>();

    // 표지판 검사
    static void glyphs(net.minecraft.client.gui.Font.PreparedText text, net.minecraft.client.gui.Font.DisplayMode mode,
                       Matrix4fc pose, int light, int phase) throws Exception {
        var groups = new LinkedHashMap<RenderType,List<net.minecraft.client.gui.font.TextRenderable>>();
        text.visit(new net.minecraft.client.gui.Font.GlyphVisitor() {
            public void acceptRenderable(net.minecraft.client.gui.font.TextRenderable glyph) {
                groups.computeIfAbsent(glyph.renderType(mode), k -> new ArrayList<>()).add(glyph);
            }
        });
        for (var e : groups.entrySet()) record(e.getKey(), phase, 3, b -> e.getValue().forEach(g -> g.render(pose,b,light,false)));
    }

    static void signText(Object[] a) throws Exception {
        var stack = (PoseStack)a[0];
        float x = (float)a[1], y = (float)a[2];
        var line = (net.minecraft.util.FormattedCharSequence)a[3];
        var mode = (net.minecraft.client.gui.Font.DisplayMode)a[5];
        int light = (int)a[6], color = (int)a[7], background = (int)a[8], outline = (int)a[9];
        var collection = new net.minecraft.client.renderer.SubmitNodeCollection(false, new net.minecraft.client.renderer.feature.phase.TranslucentFeatureRenderPhase());
        collection.submitText(stack,x,y,line,(boolean)a[4],mode,light,color,background,outline);
        int phase = !collection.solid.isEmpty() ? 0 : !collection.texts.isEmpty() ? 4 : 8;
        var pose = stack.last().pose();
        if (outline != 0) glyphs(Fonts.font.prepare8xTextOutline(line,x,y,outline),net.minecraft.client.gui.Font.DisplayMode.NORMAL,pose,light,phase);
        glyphs(Fonts.font.prepareText(line,x,y,color,(boolean)a[4],false,background),mode,pose,light,phase);
    }

    static SignText signFace(int n, boolean back) {
        var text = SignText.EMPTY.asMutable().setColor(DyeColor.byId(n & 15)).setTextGlowing(back != (n < 16));
        var filtered = net.minecraft.network.chat.Component.literal("filtered");
        var first = net.minecraft.network.chat.Component.literal(back ? "Rear" : "Front " + n);
        var second = net.minecraft.network.chat.Component.literal(back ? "----" : "Mixed").withStyle(net.minecraft.ChatFormatting.BOLD)
            .append(net.minecraft.network.chat.Component.literal(" +").withStyle(net.minecraft.ChatFormatting.RED,net.minecraft.ChatFormatting.ITALIC));
        return text.setLine(0,first,filtered).setLine(1,second,filtered)
            .setLine(2,net.minecraft.network.chat.Component.literal(back ? "§nA♥B§r" : "These words wrap to the next line"),filtered)
            .setLine(3,net.minecraft.network.chat.Component.literal(back ? "" : "i\nnext"),filtered).asImmutable();
    }

    static void signs() throws Exception {
        // Fonts.main의 외부 에셋 추출은 쓰지 않고 이 저장소의 바닐라만 올린다.
        Fonts.installDevice();
        try (var resources = new net.minecraft.server.packs.resources.MultiPackResourceManager(
                net.minecraft.server.packs.PackType.CLIENT_RESOURCES, Fonts.openPack("vanilla",Path.of("dev/ref/vanilla")))) {
            Fonts.loadFonts(resources,false,false);
            net.minecraft.locale.Language.inject(net.minecraft.client.resources.language.ClientLanguage.loadFrom(resources,List.of("en_us"),false));
            com.mojang.blaze3d.systems.RenderSystem.isRenderingLevel = true;
            var client = net.minecraft.client.Minecraft.getInstance();
            put(client,"userPropertiesFuture",java.util.concurrent.CompletableFuture.completedFuture(com.mojang.authlib.minecraft.UserApiService.OFFLINE_PROPERTIES));
            var game = empty(net.minecraft.client.renderer.GameRenderer.class);
            var cam = empty(net.minecraft.client.Camera.class);
            put(client,"gameRenderer",game);
            put(game,"mainCamera",cam);
            client.options.setCameraType(net.minecraft.client.CameraType.FIRST_PERSON);
            client.player = empty(net.minecraft.client.player.LocalPlayer.class);
            Fonts.field(net.minecraft.world.entity.LivingEntity.class,"useItem").set(client.player,new ItemStack(Items.SPYGLASS));
            cam.setEntity(client.player);
            var ctx = new BlockEntityRendererProvider.Context(null,null,null,null,null,Fonts.font,null,null);
            renderers = new HashMap<>(renderers);
            renderers.put(BlockEntityTypes.SIGN,new StandingSignRenderer(ctx));
            renderers.put(BlockEntityTypes.HANGING_SIGN,new HangingSignRenderer(ctx));
            for (boolean hanging : new boolean[]{false,true}) {
                var type = hanging ? BlockEntityTypes.HANGING_SIGN : BlockEntityTypes.SIGN;
                BlockEntityRenderer renderer = renderers.get(type);
                for (int n = 0; n < 32; n++) {
                    var bs = n < 16 ? (hanging ? Blocks.OAK_HANGING_SIGN : Blocks.OAK_SIGN).defaultBlockState().setValue(BlockStateProperties.ROTATION_16,n)
                        : (hanging ? Blocks.OAK_WALL_HANGING_SIGN : Blocks.OAK_WALL_SIGN).defaultBlockState().setValue(BlockStateProperties.HORIZONTAL_FACING,Direction.from2DDataValue(n & 3));
                    var sign = (SignBlockEntity)((SignBlock)bs.getBlock()).newBlockEntity(POS,bs);
                    Fonts.field(SignBlockEntity.class,"frontText").set(sign,signFace(n,false));
                    Fonts.field(SignBlockEntity.class,"backText").set(sign,signFace(n,true));
                    var eye = net.minecraft.world.phys.Vec3.atCenterOf(POS).add(15.5 + (n & 3)*0.5,0,0);
                    Fonts.field(net.minecraft.world.entity.Entity.class,"position").set(client.player,eye);
                    put(client.player,"startedUsingItem",(n & 3) == 2);
                    var rs = (SignRenderState)renderer.createRenderState();
                    renderer.extractRenderState(sign,rs,(n & 3)*.25f,eye,null);
                    if (rs.isTextFilteringEnabled) throw new AssertionError("필터 설정 확인");
                    world(bs,type,rs,n,sign.saveCustomOnly(registries).toString());
                }
            }
            Fonts.fonts.close();
            loadAtlases(resources);
        }
    }
    static void tickRow(String type, int n, ByteBuffer data) throws Exception {
        bytes("tick","",-1,-1,false,4,Arrays.copyOf(data.array(),data.position()));
        finish("tick",type,0,n,"-","{}");
        data.clear();
    }

    static void animationTests() throws Exception {
        var client = net.minecraft.client.Minecraft.getInstance();
        var distance = empty(net.minecraft.client.OptionInstance.class);
        put(client.options,"renderDistance",distance);
        var data = ByteBuffer.allocate(8192).order(ByteOrder.LITTLE_ENDIAN);
        var level = empty(net.minecraft.client.multiplayer.ClientLevel.class);
        put(level,"clientLevelData",empty(net.minecraft.client.multiplayer.ClientLevel.ClientLevelData.class));
        put(level,"players",List.of(client.player));
        Fonts.field(net.minecraft.client.player.AbstractClientPlayer.class,"playerInfo").set(client.player,empty(net.minecraft.client.multiplayer.PlayerInfo.class));
        var center = net.minecraft.world.phys.Vec3.atCenterOf(POS);
        ((net.minecraft.util.RandomSource)field(EnchantingTableBlockEntity.class,"RANDOM")).setSeed(2026);
        for (var type : BuiltInRegistries.BLOCK_ENTITY_TYPE) {
            BlockEntityRenderer renderer = renderers.get(type);
            if (renderer == null) continue;
            var name = BuiltInRegistries.BLOCK_ENTITY_TYPE.getKey(type).getPath();
            var bs = BuiltInRegistries.BLOCK.stream().map(Block::defaultBlockState).filter(type::isValid).findFirst().orElseThrow();
            var be = type.create(POS,bs);
            for (int chunks : new int[]{4,12}) {
                put(distance,"value",chunks);
                int r = renderer.getViewDistance();
                data.putInt(r).putInt(renderer.shouldRenderOffScreen()?1:0);
                for (double x : new double[]{0,80,r-.125,r,r+.125}) for (int y : new int[]{0,300})
                    data.putInt(renderer.shouldRender(be,center.add(x,y,0))?1:0);
                tickRow(name,chunks,data);
            }
            if (be instanceof BellBlockEntity bell) {
                bell.setLevel(level);
                put(bell,"nearbyEntities",List.of());
                bell.triggerEvent(1,5);
            }
            if (be instanceof TheEndGatewayBlockEntity) be.triggerEvent(1,0);
            var vault = new net.minecraft.world.level.block.entity.vault.VaultClientData();
            for (int t=0; t<64; t++) {
                if (be instanceof LidBlockEntity lid) {
                    if (t%27==0 || t%27==12) be.triggerEvent(1,t%27==0?2:0);
                    if (be instanceof ChestBlockEntity c) ChestBlockEntity.lidAnimateTick(level,POS,bs,c);
                    else EnderChestBlockEntity.lidAnimateTick(level,POS,bs,(EnderChestBlockEntity)be);
                    data.putFloat(lid.getOpenNess(.375f));
                } else if (be instanceof BellBlockEntity bell) {
                    BellBlockEntity.clientTick(level,POS,bs,bell);
                    data.putInt(bell.ticks).putInt(bell.shaking?bell.clickDirection.ordinal():-1);
                } else if (be instanceof TheEndGatewayBlockEntity gate) {
                    TheEndGatewayBlockEntity.beamAnimationTick(level,POS,bs,gate);
                    data.putFloat(gate.getSpawnPercent(.5f)).putFloat(gate.getCooldownPercent(.5f));
                } else if (be instanceof SkullBlockEntity skull) {
                    SkullBlockEntity.animation(level,POS,bs.setValue(AbstractSkullBlock.POWERED,t%7<4),skull);
                    data.putFloat(skull.getAnimation(.625f));
                } else if (type == BlockEntityTypes.VAULT) {
                    vault.updateDisplayItemSpin();
                    data.putFloat(vault.previousSpin()).putFloat(vault.currentSpin());
                } else if (be instanceof EnchantingTableBlockEntity book) {
                    Fonts.field(net.minecraft.world.entity.Entity.class,"position").set(client.player,center.add(t%13-6,.5,t%9-4));
                    EnchantingTableBlockEntity.bookAnimationTick(level,POS,bs,book);
                    data.putFloat(book.oOpen).putFloat(book.open).putFloat(book.oRot).putFloat(book.rot).putFloat(book.oFlip).putFloat(book.flip);
                } else break;
            }
            if (data.position()!=0) tickRow(name,64,data);
        }
    }

    static Object field(Object obj, String key) throws Exception {
        var f = (obj instanceof Class<?> c ? c : obj.getClass()).getDeclaredField(key);
        f.setAccessible(true);
        return f.get(obj instanceof Class<?> ? null : obj);
    }
    static void put(Object obj, String name, Object value) throws Exception {
        var f = (obj instanceof Class<?> c ? c : obj.getClass()).getDeclaredField(name);
        f.setAccessible(true);
        f.set(obj instanceof Class<?> ? null : obj, value);
    }
    static <T> T empty(Class<T> type) throws Exception {
        var u = Class.forName("sun.misc.Unsafe");
        return type.cast(u.getMethod("allocateInstance",Class.class).invoke(field(u,"theUnsafe"),type));
    }

    static String spec(SpecialModelRenderer.Unbaked<?> model) {
        return SpecialModelRenderers.CODEC.encodeStart(JsonOps.INSTANCE,model).getOrThrow().toString();
    }
    static String matrix(Matrix4fc m) {
        var b = new StringBuilder(Integer.toString(m.properties()));
        for (float x : m.get(new float[16])) b.append(' ').append(x);
        return b.toString();
    }
    static SignRenderState.SignTransformations signMatrix(BlockState state) {
        if (state.getBlock() instanceof WallHangingSignBlock) return HangingSignRenderer.TRANSFORMATIONS.wallTransformation(state.getValue(WallHangingSignBlock.FACING));
        if (state.getBlock() instanceof CeilingHangingSignBlock) return HangingSignRenderer.TRANSFORMATIONS.freeTransformations(state.getValue(CeilingHangingSignBlock.ROTATION));
        if (state.getBlock() instanceof WallSignBlock) return StandingSignRenderer.TRANSFORMATIONS.wallTransformation(state.getValue(WallSignBlock.FACING));
        return StandingSignRenderer.TRANSFORMATIONS.freeTransformations(state.getValue(StandingSignBlock.ROTATION));
    }
    static void line(Writer f, Object... v) throws IOException {
        for (int i=0;i<v.length;i++) f.write((i==0?"":"\t")+v[i]);
        f.write("\n");
    }
    // 조건을 푼 두 가지 결과와 원래의 부동소수점 행렬을 함께 저장한다.
    static void branch(Writer f,int id,BlockModel.Unbaked m,int variant,Matrix4fc parent) throws Exception {
        switch(m) {
            case CompositeBlockModel.Unbaked c -> {
                var p = Transformation.compose(parent,c.transformation());
                branch(f,id,c.normal(),variant,p);
                branch(f,id,c.custom(),variant,p);
            }
            case ConditionalBlockModel.Unbaked c -> {
                if (!(c.property() instanceof net.minecraft.client.renderer.block.model.properties.conditional.IsXmas)) throw new AssertionError();
                var p = Transformation.compose(parent,c.transformation());
                branch(f,id,c.onFalse(),0,p); branch(f,id,c.onTrue(),1,p);
            }
            case SelectBlockModel.Unbaked c -> {
                var p = Transformation.compose(parent,c.transformation());
                branch(f,id,c.fallback().orElseThrow(),0,p);
                for(var sw : c.unbakedSwitch().cases()) {
                    if (!sw.values().equals(List.of(net.minecraft.client.renderer.entity.CopperGolemRenderer.BLOCK_DISPLAY_CONTEXT))) throw new AssertionError();
                    branch(f,id,sw.model(),2,p);
                }
            }
            case SpecialBlockModelWrapper.Unbaked<?> s -> line(f,"special",id,variant,matrix(Transformation.compose(parent,s.transformation())),spec(s.model()));
            case BlockStateModelWrapper.Unbaked b -> {
                var p = Transformation.compose(parent,b.transformation());
                if ((p.properties() & 4)==0 || variant!=0) line(f,"ordinary",id,variant,matrix(p));
            }
            case EmptyBlockModel.Unbaked e -> line(f,"empty",id);
            default -> throw new IllegalStateException(m.toString());
        }
    }
    static void extract(String path) throws Exception {
        var skins = (Map<SkullBlock.Type,Identifier>)field(SkullBlockRenderer.class,"SKIN_BY_TYPE");
        try (var f=Files.newBufferedWriter(Path.of(path))) {
            for (var d : DyeColor.values()) line(f,"dye",d.getName(),d.getId(),AbstractSignRenderer.BRIGHT_TEXT_COLORS.pick(d));
            for (var k : SkullBlock.Types.values()) line(f,"skin",k.getSerializedName(),skins.get(k));
            for (int i=0;i<((Object[])field(DefaultPlayerSkin.class,"DEFAULT_SKINS")).length;i++)
                line(f,"skin","player"+i,DefaultPlayerSkin.get(new UUID(0,i)).body().texturePath());
            var cube = new ArrayList<Vector3fc>();
            AbstractEndPortalRenderer.getExtents(cube::add);
            for(var v:cube) line(f,"cube",v.x(),v.y(),v.z());
            for (var item:BuiltInRegistries.ITEM) {
                var k = item.components().get(DataComponents.PROVIDES_POTTERY_PATTERN);
                if (k!=null) line(f,"pot",BuiltInRegistries.ITEM.getKey(item),k.value().assetId());
            }
            for (var b:BuiltInRegistries.BLOCK) {
                var name = BuiltInRegistries.BLOCK.getKey(b);
                if(b instanceof BeaconBeamBlock glass) line(f,"beam",name,glass.getColor());
                for(var t:BuiltInRegistries.BLOCK_ENTITY_TYPE) if(renderers.containsKey(t) && t.isValid(b.defaultBlockState()))
                    line(f,"renderer",name,BuiltInRegistries.BLOCK_ENTITY_TYPE.getKey(t).getPath());
            }
            for (BlockState bs:Block.BLOCK_STATE_REGISTRY) {
                int id=Block.getId(bs);
                var m=builtins.get(bs);
                if(m!=null) branch(f,id,m,0,new Matrix4f());
                if (bs.getBlock() instanceof SignBlock sb) {
                    var sign = (SignBlockEntity)sb.newBlockEntity(POS,bs);
                    var tr=signMatrix(bs);
                    line(f,"sign",id,sign.getMaxTextLineWidth(),sign.getTextLineHeight(),matrix(tr.frontText().getMatrix()),matrix(tr.backText().getMatrix()));
                }
                if (bs.getBlock() instanceof LecternBlock) line(f,"lectern",id,bs.getValue(LecternBlock.FACING).getClockWise().toYRot());
                if (bs.getBlock() instanceof ChestBlock && bs.getValue(ChestBlock.TYPE)!=ChestType.SINGLE)
                    line(f,"other",id,ChestBlock.getConnectedDirection(bs).ordinal());
            }
        }
    }

    static final Map<SpriteId,TextureAtlasSprite> spriteCache = new HashMap<>();
    static final Map<Identifier,SpriteLoader.Preparations> atlases=new HashMap<>();
    static boolean vanillaUV, cracks, oit;
    static void loadAtlases(net.minecraft.server.packs.resources.ResourceManager resources) throws Exception {
        // 시험용으로 서로 다른 UV를 쓴 뒤 실제 아틀라스에서도 같은 모형을 검사한다.
        var filtering=empty(net.minecraft.client.OptionInstance.class);
        put(filtering,"value",net.minecraft.client.TextureFilteringMethod.NONE);
        put(net.minecraft.client.Minecraft.getInstance().options,"textureFiltering",filtering);
        for(var c:(List<AtlasManager.AtlasConfig>)field(AtlasManager.class,"KNOWN_ATLASES")) {
            if(spriteCache.keySet().stream().noneMatch(id->id.atlasLocation().equals(c.textureId()))) continue;
            var atlas=new SpriteLoader(c.textureId(),16384).loadAndStitch(resources,c.definitionLocation(),
                c.createMipmaps()?4:0,Runnable::run,c.additionalMetadata()).join();
            atlas.readyForUpload().join();
            atlases.put(c.textureId(),atlas);
        }
    }
    static TextureAtlasSprite sprite(SpriteId id) {
        if(vanillaUV) {
            var a=Objects.requireNonNull(atlases.get(id.atlasLocation()),id.toString());
            return a.regions().getOrDefault(id.texture(),a.missing());
        }
        return spriteCache.computeIfAbsent(id,k->{
            try {
                var s = empty(TextureAtlasSprite.class);
                int code=k.texture().toString().hashCode();
                float u=(code&1023)/2048f, v=(code>>>10&1023)/2048f;
                put(s,"atlasLocation",k.atlasLocation()); put(s,"u0",u); put(s,"v0",v);
                put(s,"u1",u+.375f); put(s,"v1",v+.25f);
                return s;
            } catch(Exception e) { throw new RuntimeException(e); }
        });
    }
    static long hash(byte[] data) {
        long h=0xcbf29ce484222325L;
        for(byte b:data) h=(h^(b&255))*0x100000001b3L;
        return h;
    }
    static int rawFrom = Integer.MAX_VALUE, rawTo = Integer.MAX_VALUE;
    static void bytes(String pipeline,String textures,int phase,int kind,boolean sort,int stride,byte[] data) throws Exception {
        submitted.add(currentOrder+":"+phase+":"+kind+":"+pipeline+":"+textures+":"+(sort?1:0)+":"+stride+":"+data.length+":"+Long.toHexString(hash(data)));
        if(cases >= rawFrom && cases < rawTo) Files.write(Path.of("build/block_entities/r"+cases+"_"+submitted.size()+".raw"),data);
        vertices+=data.length/stride;
        draws++;
    }
    static void record(RenderType rt,int phase,int kind,Consumer<VertexConsumer> emit) throws Exception {
        var bindings=(Map<String,?>)field(field(rt,"state"),"textures");
        var textures=new ArrayList<String>();
        for(String k:new TreeSet<>(bindings.keySet())) textures.add((k.equals("Sampler0")?"":k+"=")+field(bindings.get(k),"location"));
        var name=OldNames.pipeline(rt);
        // BufferBuilder가 덮지 않는 패딩도 양쪽 모두 0으로 둔다.
        try(var buf=new ByteBufferBuilder(65536)) {
            MemoryUtil.memSet(buf.reserve(65536),0,65536);
            buf.build().close();
            var target=new BufferBuilder(buf,rt.primitiveTopology(),rt.format());
            emit.accept(target);
            try(var mesh=target.build()) {
                byte[] data=mesh==null?new byte[0]:new byte[mesh.vertexBuffer().remaining()];
                if(mesh!=null) mesh.vertexBuffer().get(data);
                bytes(name,String.join(",",textures),phase,kind,rt.sortOnUpload(),rt.format().getVertexSize(),data);
            }
        }
    }
    static void probe(PoseStack p,String id,int light,int overlay) throws Exception {
        var model=context.entityModelSet().bakeLayer(ModelLayers.ARROW);
        record(RenderTypes.entityCutout(Identifier.parse("probe/"+id)),0,2,b->model.render(p,b,light,overlay));
    }
    public Object invoke(Object proxy,Method method,Object[] a) throws Throwable {
        if(method.isDefault()) return InvocationHandler.invokeDefault(proxy,method,a);
        currentOrder=order;
        switch(method.getName()) {
            case "order" -> { return collector((int)a[0]); }
            case "submitModel" -> {
                Model m=(Model)a[0];
                m.setupAnim(a[1]);
                var rt=(RenderType)a[3];
                record(rt,rt.hasBlending()&&!rt.forceSolidModelPhase()?2:0,2,b->m.renderToBuffer((PoseStack)a[2],
                    a[7]==null?b:((UvMapping)a[7]).wrap(b),(int)a[4],(int)a[5],(int)a[6]));
            }
            case "submitCrumblingOverlay" -> {
                var base=(RenderType)a[3];
                if(!base.affectsCrumbling()) break;
                var overlay=(CrumblingOverlay)a[7];
                Model m=(Model)a[0];
                m.setupAnim(a[1]);
                var rt=(oit&&base.hasBlending()?ModelBakery.DESTROY_TYPES_OIT:ModelBakery.DESTROY_TYPES).get(overlay.progress());
                record(rt,base.hasBlending()?8:0,2,b->m.renderToBuffer((PoseStack)a[2],
                    new SheetedDecalTextureGenerator(b,overlay.cameraPose(),1f),(int)a[4],(int)a[5],(int)a[6]));
            }
            case "submitCustomGeometry" -> {
                var rt=(RenderType)a[1];
                record(rt,rt.hasBlending()?5:0,6,b->((SubmitNodeCollector.CustomGeometryRenderer)a[2]).render(((PoseStack)a[0]).last(),b));
            }
            case "submitItem" -> probe((PoseStack)a[0],((ItemDisplayContext)a[1]).getSerializedName(),(int)a[2],(int)a[3]);
            case "submitBlockModel" -> probe((PoseStack)a[0],"block",(int)a[4],(int)a[5]);
            case "submitMovingBlock" -> {
                var b=(MovingBlockRenderState)a[1];
                submitted.add("moving,"+Block.getId(b.blockState)+","+b.blockPos.asLong());
                probe((PoseStack)a[0],"moving",LIGHT,10<<16);
            }
            case "submitText" -> signText(a);
            default -> throw new UnsupportedOperationException(method.toString());
        }
        currentOrder=0;
        return null;
    }
    static PoseStack pose() {
        var p=new PoseStack();
        p.translate(1.25f,-.125f,2.75f);
        return p;
    }
    static void finish(String kind,String name,int id,int n,String input,String nbt) throws Exception {
        line(out,vanillaUV?"atlas/"+kind:kind,name,id,n,input,nbt,String.join("|",submitted));
        submitted.clear(); currentOrder=0; cases++;
    }
    static void world(BlockState bs,BlockEntityType<?> type,BlockEntityRenderState rs,int n,String snbt) throws Exception {
        rs.blockPos=POS; rs.blockEntityType=type; rs.lightCoords=LIGHT;
        var f=BlockEntityRenderState.class.getDeclaredField("blockState");
        f.setAccessible(true); f.set(rs,bs);
        if(cracks) rs.breakProgress=new CrumblingOverlay(Block.getId(bs)%10,pose().last().copy());
        oit=(n&1)!=0;
        ((BlockEntityRenderer)renderers.get(type)).submit(rs,pose(),nodes,camera);
        finish(cracks?"break":"world",BuiltInRegistries.BLOCK_ENTITY_TYPE.getKey(type).getPath(),Block.getId(bs),n,"-",snbt);
    }
    static String encode(com.mojang.serialization.Codec codec,Object obj) {
        return codec.encodeStart(registries.createSerializationContext(net.minecraft.nbt.NbtOps.INSTANCE),obj).getOrThrow().toString();
    }
    static void special(String name,SpecialModelRenderer.Unbaked<?> model,ItemStack item,boolean foil) throws Exception {
        SpecialModelRenderer renderer=model.bake(context);
        var buf=ByteBuffer.allocate(1<<18).order(ByteOrder.LITTLE_ENDIAN);
        renderer.getExtents((Consumer<Vector3fc>)(v->buf.putFloat(v.x()).putFloat(v.y()).putFloat(v.z())));
        bytes("extents","",-1,-1,false,12,Arrays.copyOf(buf.array(),buf.position()));
        renderer.submit(renderer.extractArgument(item),pose(),nodes,LIGHT,OVERLAY,foil,0);
        finish("item",name,0,foil?1:0,spec(model),encode(ItemStack.CODEC,item));
    }

    // 내부 엔티티와 아이템은 콜백에서 같은 비대칭 모델로 자세를 검사한다.
    static net.minecraft.client.renderer.entity.EntityRenderDispatcher dispatcher() {
        return new net.minecraft.client.renderer.entity.EntityRenderDispatcher(null,null,null,null,null,null,null,null,null,null,null) {
            @Override public <S extends EntityRenderState> void submit(S s,CameraRenderState camera,double x,double y,double z,PoseStack p,SubmitNodeCollector nodes) {
                try { probe(p,"spawn",s.lightCoords,10<<16); }
                catch(Exception e) { throw new IllegalStateException(e); }
            }
        };
    }
    static ItemStackRenderState probeItem(ItemStackRenderState item,ItemDisplayContext display,float depth) throws Exception {
        put(item,"displayContext",display);
        item.newLayer().setExtents(()->new Vector3fc[]{new org.joml.Vector3f(),new org.joml.Vector3f(1,1,depth)});
        return item;
    }
    static void dynamicTests() throws Exception {
        for(int n=0;n<4;n++) {
            var dir=Direction.from2DDataValue(n);
            var camp=new CampfireBlockEntity(POS,Blocks.CAMPFIRE.defaultBlockState().setValue(CampfireBlock.FACING,dir));
            var c=new CampfireRenderState();
            c.facing=dir; c.items=new ArrayList<>();
            for(int i=0;i<4;i++) {
                var item=new ItemStackRenderState();
                if(n!=i || n==0) {
                    camp.getItems().set(i,new ItemStack(Items.POTATO));
                    probeItem(item,ItemDisplayContext.FIXED,1);
                }
                c.items.add(item);
            }
            world(camp.getBlockState(),camp.getType(),c,n,camp.getUpdateTag(registries).toString());
            var shelf=new ShelfBlockEntity(POS,Blocks.OAK_SHELF.defaultBlockState().setValue(ShelfBlock.FACING,dir));
            var s=new ShelfRenderState();
            s.facing=dir; s.alignToBottom=n%2==1;
            put(shelf,"alignItemsToBottom",s.alignToBottom);
            for(int i=0;i<3;i++) {
                shelf.getItems().set(i,new ItemStack(Items.STONE));
                s.items[i]=probeItem(new ItemStackRenderState(),ItemDisplayContext.ON_SHELF,1);
            }
            world(shelf.getBlockState(),shelf.getType(),s,n,shelf.getUpdateTag(registries).toString());
            float t=n*.25f;
            for(boolean trial:new boolean[]{false,true}) {
                var a=new SpawnerRenderState();
                a.displayEntity=new EntityRenderState(); a.displayEntity.lightCoords=LIGHT;
                a.scale=.53125f/(n%2==0?1:1.95f);
                a.spin=(float)net.minecraft.util.Mth.lerp((double)t,4.75,17.125)*10;
                var bs=trial?Blocks.TRIAL_SPAWNER.defaultBlockState().setValue(TrialSpawnerBlock.STATE,
                    net.minecraft.world.level.block.entity.trialspawner.TrialSpawnerState.ACTIVE):Blocks.SPAWNER.defaultBlockState();
                String id=n%2==0?"pig":"zombie";
                world(bs,trial?BlockEntityTypes.TRIAL_SPAWNER:BlockEntityTypes.MOB_SPAWNER,a,n,
                    "{"+(trial?"spawn_data":"SpawnData")+":{entity:{id:'minecraft:"+id+"'}}}");
            }
            var b=new BeaconRenderState();
            b.animationTime=31+t; b.beamRadiusScale=n==2?1.5f:1;
            b.sections.add(new BeaconRenderState.Section(0xffabcdef,7));
            if(n>0) b.sections.add(new BeaconRenderState.Section(0xff13579b,12));
            if(n>1) b.sections.add(new BeaconRenderState.Section(0xff304050,1));
            world(Blocks.BEACON.defaultBlockState(),BlockEntityTypes.BEACON,b,n,"{}");
            var gate=new TheEndGatewayBlockEntity(POS,Blocks.END_GATEWAY.defaultBlockState());
            put(gate,"age",n==1?75L:n==2?168L:500L);
            if(n==3) put(gate,"teleportCooldown",28);
            var g=new EndGatewayRenderState();
            g.facesToShow.addAll(EnumSet.allOf(Direction.class));
            if(gate.isSpawning()||gate.isCoolingDown()) {
                boolean spawn=gate.isSpawning();
                g.animationTime=31+t;
                g.scale=net.minecraft.util.Mth.sin((spawn?gate.getSpawnPercent(t):gate.getCooldownPercent(t))*(float)Math.PI);
                g.height=net.minecraft.util.Mth.floor(g.scale*(spawn?319.0:50.0));
                g.color=net.minecraft.util.CommonColors.TEXTURE_TINT_COLORS.pick(spawn?DyeColor.MAGENTA:DyeColor.PURPLE);
            }
            world(gate.getBlockState(),gate.getType(),g,n,gate.getUpdateTag(registries).toString());
        }
        for(var dir:Direction.values()) {
            for(int i=1;i<=3;i++) {
                var brush=new BrushableBlockEntity(POS,Blocks.SUSPICIOUS_SAND.defaultBlockState().setValue(BlockStateProperties.DUSTED,i));
                put(brush,"item",new ItemStack(Items.DIAMOND)); put(brush,"hitDirection",dir);
                var b=new BrushableBlockRenderState();
                b.dustProgress=i; b.hitDirection=dir;
                probeItem(b.itemState,ItemDisplayContext.FIXED,1);
                world(brush.getBlockState(),brush.getType(),b,i,brush.getUpdateTag(registries).toString());
            }
            for(int mode=0;mode<3;mode++) {
                int n=dir.ordinal()+6*mode;
                boolean extend=mode!=1;
                var bs=Blocks.MOVING_PISTON.defaultBlockState().setValue(BlockStateProperties.FACING,dir);
                var head=Blocks.PISTON_HEAD.defaultBlockState().setValue(BlockStateProperties.FACING,dir);
                var moved=mode==2?head:extend?Blocks.STONE.defaultBlockState():Blocks.STICKY_PISTON.defaultBlockState().setValue(BlockStateProperties.FACING,dir);
                var be=new net.minecraft.world.level.block.piston.PistonMovingBlockEntity(POS,bs,moved,dir,extend,mode!=0);
                put(be,"progressO",mode==2?.5f:.125f); put(be,"progress",mode==2?1f:.625f);
                float t=n%4*.25f;
                var p=new PistonHeadRenderState();
                p.block=new MovingBlockRenderState();
                p.block.blockPos=POS.relative(be.getMovementDirection().getOpposite());
                p.block.blockState=moved;
                if(mode==2) p.block.blockState=head.setValue(BlockStateProperties.SHORT,be.getProgress(t)<=.5f);
                if(!extend) {
                    p.block.blockState=head.setValue(net.minecraft.world.level.block.piston.PistonHeadBlock.TYPE,PistonType.STICKY)
                        .setValue(BlockStateProperties.SHORT,be.getProgress(t)>=.5f);
                    p.base=new MovingBlockRenderState(); p.base.blockPos=POS;
                    p.base.blockState=moved.setValue(BlockStateProperties.EXTENDED,true);
                }
                p.xOffset=be.getXOff(t); p.yOffset=be.getYOff(t); p.zOffset=be.getZOff(t);
                world(bs,be.getType(),p,n,be.getUpdateTag(registries).toString());
            }
        }
        for(int n=0;n<10;n++) {
            var vault=new net.minecraft.world.level.block.entity.vault.VaultBlockEntity(POS,Blocks.VAULT.defaultBlockState());
            var stack=new ItemStack(n<5?Items.APPLE:Items.DIAMOND_BLOCK,Math.max(1,n%5*16));
            vault.getSharedData().setDisplayItem(stack);
            var s=new VaultRenderState();
            s.spin=net.minecraft.util.Mth.rotLerp(n%4*.25f,177f,-173f);
            s.displayItem=new ItemClusterRenderState();
            s.displayItem.count=ItemClusterRenderState.getRenderedAmount(stack.getCount());
            s.displayItem.seed=ItemClusterRenderState.getSeedForItemStack(stack);
            probeItem(s.displayItem.item,ItemDisplayContext.GROUND,n<5?.0625f:1);
            world(vault.getBlockState(),vault.getType(),s,n,vault.getUpdateTag(registries).toString());
        }
        try(var ignored=net.minecraft.gizmos.Gizmos.withCollector(BlockEntityRender::gizmo)) {
            outlineTests();
        }
    }
    // Gizmos는 정점 제출 대신 그릴 도형과 색을 넘긴다.
    static net.minecraft.gizmos.GizmoProperties gizmo(net.minecraft.gizmos.Gizmo g) {
        if(g instanceof net.minecraft.gizmos.CuboidGizmo c) {
            var box=c.aabb();
            var b=new StringBuilder("box");
            for(double d:new double[]{box.minX,box.minY,box.minZ,box.maxX,box.maxY,box.maxZ}) b.append(',').append(Long.toHexString(Double.doubleToRawLongBits(d)));
            b.append(',').append(Integer.toHexString(c.style().hasFill()?c.style().fill():c.style().stroke()));
            submitted.add(b+","+(c.style().hasFill()?1:0)+","+(c.coloredCornerStroke()?1:0));
        } else if(g instanceof net.minecraft.gizmos.TextGizmo t) {
            var p=t.pos();
            submitted.add("marker,"+Long.toHexString(Double.doubleToRawLongBits(p.x()))+","+Long.toHexString(Double.doubleToRawLongBits(p.y()))+
                ","+Long.toHexString(Double.doubleToRawLongBits(p.z()))+","+t.text());
        } else throw new AssertionError(g);
        return net.minecraft.gizmos.GizmoCollector.IGNORED;
    }
    static void outlineTests() throws Exception {
        int i=0;
        for(var rot:Rotation.values()) for(var mirror:Mirror.values()) {
            var bs=Blocks.STRUCTURE_BLOCK.defaultBlockState().setValue(StructureBlock.MODE,StructureMode.SAVE);
            var be=new StructureBlockEntity(POS,bs);
            be.setStructurePos(new BlockPos(-2,1,3));
            be.setStructureSize(new Vec3i(2,1,3));
            be.setRotation(rot); be.setMirror(mirror); be.setShowAir(i%2==1);
            var s=new BlockEntityWithBoundingBoxRenderState();
            s.isVisible=true; s.box=be.getRenderableBox(); s.mode=be.renderMode();
            if(be.getShowAir()) {
                s.invisibleBlocks=new BlockEntityWithBoundingBoxRenderState.InvisibleBlockType[6];
                for(int j=0;j<6;j++) s.invisibleBlocks[j]=BlockEntityWithBoundingBoxRenderState.InvisibleBlockType.AIR;
            }
            world(bs,be.getType(),s,i++,be.getUpdateTag(registries).toString());
        }
        for(int n=0;n<4;n++) {
            var bs=Blocks.TEST_INSTANCE_BLOCK.defaultBlockState();
            var test=new TestInstanceBlockEntity(POS,bs);
            var status=TestInstanceBlockEntity.Status.values()[Math.min(n,2)];
            var error=net.minecraft.network.chat.Component.literal("failed");
            test.set(new TestInstanceBlockEntity.Data(Optional.empty(),new Vec3i(2,3,5),Rotation.NONE,false,status,n==3?Optional.of(error):Optional.empty()));
            var s=new TestInstanceRenderState();
            var box=s.blockEntityWithBoundingBoxRenderState=new BlockEntityWithBoundingBoxRenderState();
            box.blockPos=POS; box.isVisible=true; box.mode=test.renderMode();
            box.box=new BoundingBoxRenderable.RenderableBox(new BlockPos(0,1,1),test.getSize());
            var b=s.beaconRenderState=new BeaconRenderState();
            b.beamRadiusScale=1; b.animationTime=31+n*.25f;
            if(n==3) {
                b.sections.add(new BeaconRenderState.Section(0xffff0000,1));
                var marker=new TestInstanceBlockEntity.ErrorMarker(POS.above(),error);
                test.getErrorMarkers().add(marker); s.errorMarkers.add(marker);
            } else for(var section:test.getBeamSections()) b.sections.add(new BeaconRenderState.Section(section.getColor(),section.getHeight()));
            world(bs,test.getType(),s,n,test.getUpdateTag(registries).toString());
        }
    }
    static BannerPatternLayers layers(int n) {
        var registry=registries.lookupOrThrow(Registries.BANNER_PATTERN);
        var list=new BannerPatternLayers.Builder();
        var keys=List.of(BannerPatterns.CREEPER,BannerPatterns.STRIPE_LEFT,BannerPatterns.GRADIENT,BannerPatterns.FLOW);
        for(int i=0;i<n;i++) list.add(registry.getOrThrow(keys.get(i%keys.size())),DyeColor.values()[(i*7+3)&15]);
        return list.build();
    }
    static PotDecorations sherds() {
        return new PotDecorations(Optional.of(new ItemStackTemplate(Items.ANGLER_POTTERY_SHERD)),
            Optional.of(new ItemStackTemplate(Items.ARCHER_POTTERY_SHERD)),Optional.empty(),Optional.of(new ItemStackTemplate(Items.BLADE_POTTERY_SHERD)));
    }
    static void specials() throws Exception {
        var base=new ItemStack(Items.STONE);
        special("bell",new BellSpecialRenderer.Unbaked(),base,true);
        special("conduit",new ConduitSpecialRenderer.Unbaked(),base,false);
        special("player_head",new PlayerHeadSpecialRenderer.Unbaked(),base,false);
        for (var profile : List.of(net.minecraft.world.item.component.ResolvableProfile.createUnresolved("Alex"),
                net.minecraft.world.item.component.ResolvableProfile.createUnresolved(new UUID(123456789L,-8675309L)))) {
            var head = new ItemStack(Items.PLAYER_HEAD);
            head.set(DataComponents.PROFILE,profile);
            special("player_head",new PlayerHeadSpecialRenderer.Unbaked(),head,false);
        }
        for(var k:SkullBlock.Types.values()) {
            special("head",new SkullSpecialRenderer.Unbaked(k),base,false);
            special("head",new SkullSpecialRenderer.Unbaked(k,Optional.of(Identifier.parse("test:custom/skull")),7.375f),base,true);
        }
        for(var t:EndCubeSpecialRenderer.Type.values()) special("end_cube",new EndCubeSpecialRenderer.Unbaked(t),base,false);
        for(var weather:WeatheringCopper.WeatherState.values()) for(var p:CopperGolemStatueBlock.Pose.values())
            special("copper_golem_statue",new CopperGolemStatueSpecialRenderer.Unbaked(weather,p),base,true);
        for(float q:new float[]{0,.37f,1}) {
            special("book",new BookSpecialRenderer.Unbaked(77*q,1-q,q*.5f),base,false);
            special("shulker_box",new ShulkerBoxSpecialRenderer.Unbaked(Identifier.parse("shulker_lime"),q),base,false);
            for(var t:ChestType.values()) special("chest",new ChestSpecialRenderer.Unbaked(ChestSpecialRenderer.TRAPPED.select(t),q,t),base,false);
        }
        for(boolean foil:new boolean[]{false,true}) {
            special("trident",new TridentSpecialRenderer.Unbaked(),new ItemStack(Items.TRIDENT),foil);
            for(int count:new int[]{0,1,4,19}) {
                var shield=new ItemStack(Items.SHIELD);
                shield.set(DataComponents.BANNER_PATTERNS,layers(count));
                if(count>1) shield.set(DataComponents.BASE_COLOR,DyeColor.MAGENTA);
                special("shield",new ShieldSpecialRenderer.Unbaked(),shield,foil);
                var banner=new ItemStack(Items.BANNER.pick(DyeColor.BLUE));
                banner.set(DataComponents.BANNER_PATTERNS,layers(count));
                for(var a:BannerBlock.AttachmentType.values()) special("banner",new BannerSpecialRenderer.Unbaked(DyeColor.BLUE,a),banner,foil);
            }
            var pot=new ItemStack(Items.DECORATED_POT);
            if(foil) pot.set(DataComponents.POT_DECORATIONS,sherds());
            special("decorated_pot",new DecoratedPotSpecialRenderer.Unbaked(),pot,foil);
        }
    }
    static void displays() throws Exception {
        var contexts=List.of(net.minecraft.client.renderer.entity.DisplayRenderer.BLOCK_DISPLAY_CONTEXT,
            net.minecraft.client.renderer.entity.CopperGolemRenderer.BLOCK_DISPLAY_CONTEXT,
            net.minecraft.client.renderer.entity.AbstractMinecartRenderer.BLOCK_DISPLAY_CONTEXT,
            net.minecraft.client.renderer.entity.EndermanRenderer.BLOCK_DISPLAY_CONTEXT);
        for(BlockState bs:Block.BLOCK_STATE_REGISTRY) {
            var model=builtins.get(bs);
            if(model==null) {
                if(!bs.is(Blocks.STONE) && !(bs.getBlock() instanceof BedBlock) && !(bs.getBlock() instanceof SignBlock)) continue;
                if(bs!=bs.getBlock().defaultBlockState()) continue;
                model=new BlockStateModelWrapper.Unbaked(bs,List.of(),Optional.empty());
            }
            var baked=model.bake(context,new Matrix4f());
            boolean select=model instanceof SelectBlockModel.Unbaked;
            for(int i=0;i<contexts.size();i++) {
                if (i>0 && !select && bs!=bs.getBlock().defaultBlockState()) continue;
                var result=new BlockModelRenderState();
                baked.update(result,bs,contexts.get(i),42L);
                result.blockLightCoords=bs.emissiveRendering()?15728880:net.minecraft.util.LightCoordsUtil.pack(bs.getLightEmission(),0);
                result.submit(pose(),nodes,LIGHT,OVERLAY,0);
                finish("block",select?"select":model instanceof CompositeBlockModel.Unbaked?"composite":"ordinary",
                    Block.getId(bs),i,ChestRenderer.xmasTextures()?"1":"0","{}");
            }
        }
    }
    static void worldModels() throws Exception {
        for(var bs:Block.BLOCK_STATE_REGISTRY) {
            var b=bs.getBlock();
            if(vanillaUV && !(b instanceof ChestBlock || b instanceof EnderChestBlock || b instanceof ShulkerBoxBlock ||
                b instanceof AbstractBannerBlock || b instanceof BellBlock || b instanceof DecoratedPotBlock || b instanceof ConduitBlock)) continue;
            if(!(b instanceof EntityBlock eb)) continue;
            if(!(b instanceof ChestBlock || b instanceof EnderChestBlock || b instanceof ShulkerBoxBlock || b instanceof AbstractSkullBlock ||
                b instanceof AbstractBannerBlock || b instanceof CopperGolemStatueBlock || b instanceof BellBlock || b instanceof LecternBlock ||
                b instanceof DecoratedPotBlock || b instanceof EnchantingTableBlock || b instanceof ConduitBlock || b instanceof EndPortalBlock)) continue;
            var be=eb.newBlockEntity(POS,bs);
            if(be==null) continue;
            var type=be.getType();
            BlockEntityRenderer renderer=renderers.get(type);
            if(renderer==null) throw new AssertionError(b);
            int variants=b instanceof ConduitBlock || b instanceof EnchantingTableBlock?8:
                b instanceof ChestBlock || b instanceof EnderChestBlock || b instanceof DecoratedPotBlock?4:1;
            for(int i=0;i<(cracks?1:variants);i++) {
                int n=(Block.getId(bs)+i)%8;
                float partial=(n%4)*.25f, time=33*n+partial;
                float open=net.minecraft.util.Mth.lerp(partial,n*.1f,n*.1f+.1f);
                BlockEntityRenderState s=renderer.createRenderState();
                String tag="{}";
                if(cracks && b instanceof AbstractSkullBlock skull && skull.getType()==SkullBlock.Types.PLAYER) {
                    put(be,"owner",net.minecraft.world.item.component.ResolvableProfile.createUnresolved("Alex"));
                    tag=be.saveCustomOnly(registries).toString();
                }
                if(!(s instanceof ChestRenderState)) renderer.extractRenderState(be,s,partial,net.minecraft.world.phys.Vec3.ZERO,null);
                switch(s) {
                    case ChestRenderState c -> {
                        c.facing=bs.getValue(ChestBlock.FACING);
                        c.type=bs.getValueOrElse(ChestBlock.TYPE,ChestType.SINGLE);
                        var material=ChestRenderer.class.getDeclaredMethod("getChestMaterial",BlockEntity.class,boolean.class);
                        material.setAccessible(true);
                        c.material=(ChestRenderState.ChestMaterialType)material.invoke(null,be,n%2==1);
                        c.open=open;
                    }
                    case BannerRenderState a -> {
                        a.phase=(Math.floorMod(POS.getX()*7+POS.getY()*9+POS.getZ()*13+111,100)+partial)/100;
                        a.patterns=layers(n%4);
                        tag="{patterns:"+encode(BannerPatternLayers.CODEC,a.patterns)+"}";
                    }
                    case BellRenderState a -> { a.ticks=n+partial; a.shakeDirection=n<6?Direction.values()[n]:null; }
                    case ShulkerBoxRenderState a -> a.progress=open;
                    case SkullBlockRenderState a -> a.animationProgress=time;
                    case DecoratedPotRenderState a -> {
                        a.wobbleStyle=DecoratedPotBlockEntity.WobbleStyle.values()[n%2];  // 26.4 는 흔들림의 종류를 정말로 가른다 (26.3 은 언제나 NEGATIVE)
                        a.wobbleProgress=(n+partial)/a.wobbleStyle.duration;
                        if(n>1) { a.decorations=sherds(); tag="{sherds:"+encode(PotDecorations.CODEC,a.decorations)+"}"; }
                    }
                    case ConduitRenderState a -> {
                        a.isActive=n>0; a.isHunting=n%2==1; a.activeRotation=(n*17+partial)*-.0375f;
                        a.animationPhase=33*n/66%3; a.animTime=time;
                    }
                    case EnchantTableRenderState a -> {
                        a.time=time; a.open=open; a.yRot=.375f*n; a.flip=n*.75f-2.125f;
                    }
                    default -> {}
                }
                if(s instanceof ConduitRenderState && n>=4) camera.orientation.set(0f,.6f,0f,.8f);
                world(bs,type,s,n,tag);
                camera.orientation.identity();
            }
        }
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        Stubs.fill();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        registries=net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);
        var models=EntityModelSet.vanilla();
        var ordinary=new net.minecraft.client.renderer.block.dispatch.BlockStateModel() {
            public void collectParts(net.minecraft.util.RandomSource random,List<net.minecraft.client.renderer.block.dispatch.BlockStateModelPart> parts) { parts.add(null); }
            public net.minecraft.client.resources.model.sprite.Material.Baked particleMaterial() { return null; }
            public int materialFlags() { return 0; }
        };
        // 스킨은 통신하지 않고 프로필별 기본 그림만 사용한다.
        var skins = new net.minecraft.client.renderer.PlayerSkinRenderCache(null,null,null) {
            @Override public RenderInfo getOrDefault(net.minecraft.world.item.component.ResolvableProfile p) {
                var profile=p.partialProfile();
                return new RenderInfo(profile,DefaultPlayerSkin.get(profile),p.skinPatch());
            }
        };
        context=new BlockModel.BakingContext(models,BlockEntityRender::sprite,skins,b->ordinary,EmptyBlockModel.INSTANCE);
        renderers=BlockEntityRenderers.createEntityRenderers(new BlockEntityRendererProvider.Context(null,null,null,dispatcher(),models,null,context.sprites(),skins));
        builtins=BuiltInBlockModels.createBlockModels(BlockColors.createDefault());
        if(args.length>1 && !args[1].equals("-")) extract(args[1]);
        if(args.length>2) rawFrom=Integer.parseInt(args[2]);
        if(args.length>3) rawTo=Integer.parseInt(args[3]);
        try(var f=Files.newBufferedWriter(Path.of(args[0]))) {
            out=f;
            specials();
            displays();
            worldModels();
            cracks=true;
            worldModels();
            cracks=false;
            dynamicTests();
            signs();
            animationTests();
            // 항아리는 옆면 그림을 캐시하므로 아틀라스를 바꿀 때 렌더러도 다시 만든다.
            vanillaUV=true;
            renderers=BlockEntityRenderers.createEntityRenderers(new BlockEntityRendererProvider.Context(null,null,null,dispatcher(),models,null,context.sprites(),skins));
            specials();
            worldModels();
            for(var a:atlases.values()) a.regions().values().forEach(s->s.contents().close());
            line(f,"end",cases,draws,vertices);
        }
        System.out.printf("블록 엔티티 %d종, 상태 %d, 제출 %d, 정점 및 범위 점 %d%n",renderers.size(),cases,draws,vertices);
        System.exit(0);
    }
}
