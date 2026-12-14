from docx import Document
from docx.shared import Cm, Pt, RGBColor
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from pathlib import Path
D=Document(); sec=D.sections[0]; sec.page_height=Cm(29.7); sec.page_width=Cm(21); sec.top_margin=Cm(1.7); sec.bottom_margin=Cm(1.7); sec.left_margin=Cm(1.8); sec.right_margin=Cm(1.8)
for name in ['Normal','Title','Heading 1','Heading 2']:
 s=D.styles[name]; s.font.name='Microsoft YaHei'; s._element.get_or_add_rPr().rFonts.set(qn('w:eastAsia'),'Microsoft YaHei'); s.font.color.rgb=RGBColor(0,0,0)
D.styles['Normal'].font.size=Pt(10)
D.styles['Normal'].paragraph_format.space_after=Pt(5)
D.styles['Normal'].paragraph_format.line_spacing=1.12
D.styles['Title'].font.size=Pt(22)
D.styles['Heading 1'].font.size=Pt(16)
D.styles['Heading 2'].font.size=Pt(12)
footer=sec.footer.paragraphs[0]; footer.alignment=2
r=footer.add_run(); fld=OxmlElement('w:fldSimple'); fld.set(qn('w:instr'),'PAGE'); r._r.addnext(fld)
def p(t): D.add_paragraph(t)
def h(t): D.add_heading(t,1)
def page(t): D.add_page_break(); h(t)
def table(headers,rows,widths):
 t=D.add_table(rows=1, cols=len(headers)); t.autofit=False
 for i,w in enumerate(widths): t.columns[i].width=Cm(w)
 for c,txt in zip(t.rows[0].cells,headers): c.text=txt
 for row in rows:
  for c,txt in zip(t.add_row().cells,row): c.text=txt
 for ri,row in enumerate(t.rows):
  pr=row._tr.get_or_add_trPr(); no=OxmlElement('w:cantSplit'); pr.append(no)
  if ri==0: pr.append(OxmlElement('w:tblHeader'))
  for i,c in enumerate(row.cells):
   c.width=Cm(widths[i]); c.vertical_alignment=1
   cp=c._tc.get_or_add_tcPr(); sh=OxmlElement('w:shd'); sh.set(qn('w:fill'),'DCE6F1' if ri==0 else 'FFFFFF'); cp.append(sh)
   borders=OxmlElement('w:tcBorders')
   for side in ['top','left','bottom','right']:
    e=OxmlElement('w:'+side); e.set(qn('w:val'),'single'); e.set(qn('w:sz'),'4'); e.set(qn('w:color'),'D9D9D9'); borders.append(e)
   cp.append(borders)
   mar=OxmlElement('w:tcMar')
   for side in ['top','left','bottom','right']:
    e=OxmlElement('w:'+side); e.set(qn('w:w'),'65'); e.set(qn('w:type'),'dxa'); mar.append(e)
   cp.append(mar)
   for par in c.paragraphs:
    par.paragraph_format.space_after=Pt(2); par.paragraph_format.space_before=Pt(2)
    for run in par.runs: run.font.size=Pt(9); run.bold=ri==0
D.add_paragraph('MyEngine 功能清单与改造路线',style='Title')
p('整理日期  2026年11月8日    项目  D:\\game_engine\\My_engine')
p('目标是在当前引擎基础上，逐步扩展到 GameGen 视频展示的功能范围。现有 Application、Layer、Scene、Entity、编辑器和 Play/Stop 框架可以保留；渲染、材质、资源、动画等子系统需要分阶段改造。')
p('视频功能状态依据作者公开更新记录。项目现状依据本次代码核查。下列清单区分作者声明的功能、当前项目已有能力与后续建议，不代表对视频引擎源码和性能的验证。')
h('1 渲染功能清单')
table(['技术','功能与实现范围'],[
('WebGPU 和 Dawn','底层图形接口与实现；作者已移除原 bgfx 渲染路径。'),('Clustered Forward+','按视锥空间集群筛选光源，减少多光源无效计算。'),('PBR 与 IBL','物理材质和环境光照；包含 BRDF LUT、GGX 环境预过滤。'),('CSM 与 PCF','6 级级联阴影、阴影过滤及级联稳定处理。'),('SSAO','深度重建环境遮蔽；半分辨率计算、深度感知模糊。'),('Bloom 与 MSAA','高亮区域辉光，以及几何边缘多重采样抗锯齿。'),('动态天空','Hosek–Wilkie 解析模型、昼夜过渡与太阳参数。'),('指数高度雾','根据高度与距离计算逐像素雾效。'),('体积光','视锥 froxel 网格及沿视线积分。'),('多反射探针','捕获直接光与天空，为局部环境提供预过滤反射。'),('集群贴花','在表面叠加弹孔、污渍等细节，并按集群筛选。'),('WBOIT 与透明阴影','加权混合近似透明叠加；作者称透明阴影采用 UE 类双贴图方案。'),('蒙皮阴影','骨骼动画变形同步参与阴影绘制。'),('子网格材质与法线','逐 Section 多材质、16 个纹理槽、法线 G 通道约定及双面切线手性修复。')],[4.2,13.2])
page('2 材质 编辑器 物理与工程功能')
table(['系统','作者声明的功能'],[
('材质图','DAG 节点连接、实时 WGSL 生成、编辑热更新、三种预览网格；两种着色模型、三种混合模式，支持抖动镂空。'),('动态材质','Time/Sine 动画节点、WPO 世界位置偏移；材质实例链、运行时动态材质、参数化与自定义 WGSL 节点；JSON 保存。'),('资源导入','FBX 单位换算、预变换、外部纹理处理、批量导入。'),('纹理与模型工具','纹理平移缩放、RGBA 通道与 Mip 查看；模型材质槽、球/盒/凸包生成、碰撞线框；模型预览与三维缩略图。'),('动画工具','片段起止时间和速度；整数/布尔条件、过渡混合、比例混合、骨骼分层混合；JS 驱动黑板；动画图 JSON 和时间轴。'),('场景编辑','Scene Explorer、统一属性面板、图标图集、中文字体；PIE 使用场景副本隔离编辑状态。'),('物理系统','Jolt 与 IPhysicsBackend；简单/复杂碰撞、通道和响应矩阵、多刚体、复合形状、缩放重建、非均匀椭球。'),('角色与物理更新','胶囊角色及 CharacterVirtual，地面/坡面/跳跃；固定 60 Hz 更新与相邻物理状态插值。'),('玩法框架','World、GameMode、PlayerController、Pawn 分工；QuickJS；场景启动资产；第一人称角色；子弹反弹、命中计数、超时销毁；力/冲量/速度 API。'),('工程设施','反射与类型系统、近 300 个单元测试；RAII 性能埋点、层级调用树、Inclusive/Exclusive 统计、双线程采样和开关。'),('底层架构','逻辑/渲染双线程、帧资源池、管线缓存、显式 BindGroupLayout；平台模块、集中配置与模块重组，移除 EnTT 依赖。')],[3.4,14])
D.add_heading('功能状态说明',2)
p('DDGI 动态漫反射全局光照和 GTAO 均为实现后移除的实验。作者最终保留反射探针与 SSAO，不能把 DDGI 和 GTAO 记为当前保留功能。碰撞通道与响应矩阵被作者注明尚未经过实际玩法验证。')
p('固定 60 Hz 不自动等于严格确定性。Jolt 还要求一致的初始状态、修改模拟的调用顺序及相应构建条件。作者的单场景性能数字也不能直接外推到本项目。')
page('3 当前项目基础与改造清单')
p('已有基础包括窗口和事件、输入与 Layer、OpenGL 3.3、静态模型与贴图、编辑器视口及整数拾取、属性面板和平移坐标轴、场景保存加载、Play/Stop 副本、原生脚本生命周期，以及 Jolt 盒刚体物理。')
p('当前画面使用单方向光、前向逐模型绘制和 Phong 高光。场景面板是平面实体列表，尚未具有父子 Transform 层级。脚本配置目前主要是 Rotate，物理对外接口主要是 Step 和 SyncTransforms。')
table(['改造项','当前限制','需要增加或调整'],[
('职责划分','GameLayer 集中了渲染、UI、脚本、物理和场景操作。','提取 SceneRenderer、SceneRuntime；逐步拆出 EditorCamera 与各编辑器面板。'),('材质独立','Model 内部写死 diffuse/specular 及高光参数。','Material、MaterialInstance、默认贴图、子网格材质槽、每实体材质覆盖。'),('纹理与颜色','8 位 RGBA8 纹理，缺少色彩空间语义。','sRGB/Linear 区分、HDR 浮点载入、Cubemap 与明确纹理规格。'),('帧缓冲','RGBA8 和整数拾取附件；深度是 Renderbuffer。','可配置附件、浮点颜色、可采样深度、Resize、MSAA Resolve。拾取 ID 单独处理。'),('渲染步骤','单一模型 Shader 与单次场景绘制流程。','先手工组织 RenderPass；支持阴影、场景颜色和后处理等不同输入输出。'),('灯光与顶点','方向光参数写在绘制代码里，顶点只有位置/法线/UV。','灯光组件；法线贴图所需切线及手性；后续独立加入骨骼索引和权重。'),('资源管理','资源与 GPU 创建耦合；资源浏览主要筛选 OBJ。','AssetManager、导入配置、缓存、稳定资源标识；分离 CPU 导入与 GPU 上传。')],[2.5,6.3,8.6])
D.add_heading('主要文件位置',2)
p('以 D:\\game_engine\\My_engine 为根目录：\nSandbox/src/SandboxApp.cpp\nEngine/include/MyEngine/Renderer/Model.h\nEngine/src/Renderer/Model.cpp\nEngine/src/Platform/OpenGLFramebuffer.cpp\nSandbox/assets/shaders/model.frag')
page('4 运行时改造与架构边界')
table(['改造项','需要增加或调整','关键约束'],[
('动画导入','保留节点、骨骼、权重、动画片段；增加 Animator 与蒙皮绘制。','现有 aiProcess_PreTransformVertices 会烘焙变换并移除动画，应增加独立导入路径。'),('场景引用','父子关系、稳定实体标识、实体引用映射。','当前 ID 仅在场景内有效；保存加载时需要保留引用关系。'),('物理能力','球、胶囊、凸包、静态网格、运动学刚体；力/冲量/速度、射线、接触事件和动态增删。','当前旋转脚本会跳过物理实体；以后应通过物理接口控制运动。'),('角色与插值','CharacterVirtual；固定更新钩子；保存前后两次物理状态。','插值只影响显示，不将插值后的姿态写回模拟。'),('脚本和属性','先引入脚本注册表与最小属性元数据，再按需求接 QuickJS 和完整反射。','明确脚本实例生命周期、实体失效、异常处理和物理访问方式。'),('编辑器工具','材质、纹理、模型、动画预览与编辑；资源属性保存。','工具应依赖稳定的运行时数据和资产格式，避免先做界面再补底层。'),('集群与体积光','Compute Shader、SSBO、集群列表、体积网格及调试显示。','典型 GPU 实现需 OpenGL 4.3+；同步更新 GLAD 并检测设备能力。'),('逻辑渲染双线程','渲染快照或命令包、帧资源池、同步与安全销毁。','不能简单把 Render 或 Model 构造放入 std::thread；OpenGL 对象依赖上下文。'),('WebGPU 迁移','WGSL、资源绑定、Pipeline、上传同步及 ImGui 后端适配。','属于单独的后端工程，不能仅替换库或修改几行 API。')],[2.5,7.3,7.6])
D.add_heading('可以保留的部分',2)
p('保留 Application 主循环、Layer 调度、Scene/Entity 组织、编辑器面板模式、场景序列化机制、Play/Stop 副本和 Jolt 封装方向。当前 Entity 容器可以继续使用，不必为增加画面效果立即替换成通用 ECS。')
D.add_heading('后端选择',2)
p('以实现相同功能和画面为目标，可沿用 OpenGL，按需升级能力。若明确要学习视频相同的 Dawn/WGSL 技术栈，应在基础材质、PBR 和简单阴影稳定之后、开发大量复杂渲染步骤之前安排迁移，减少后续重复工作。')
page('5 分阶段路线图 上')
steps=[
('0 整理职责','提取 SceneRenderer、SceneRuntime；加入 CPU/GPU 基础计时。','背包显示、拾取、坐标轴、场景存取、Play/Stop 和物理行为保持正常。'),
('1 资源与材质','独立 Material 和实例、资源缓存、默认纹理、稳定资源引用。','两个实体共享模型但可使用不同材质；缺少贴图仍能显示并保存配置。'),
('2 灯光与 HDR','灯光组件；方向/点/聚光灯；线性色彩、浮点附件、曝光与色调映射。','场景可编辑灯光；亮度和曝光变化可控，高亮信息保留。'),
('3 PBR 与法线','金属度/粗糙度材质、切线空间法线贴图及新 Shader。','同一模型可表现不同材料；法线贴图正确改变受光细节。'),
('4 阴影','单方向光 Shadow Map，再 PCF，最后 CSM。','物体向地面投影；移动相机时阴影稳定，提供阴影调试视图。'),
('5 环境光照','天空盒、HDR 环境、Cubemap、IBL、BRDF LUT 和 GGX 预过滤。','金属反射环境；更换环境后照明和反射同步变化。'),
('6 后处理','逐项增加 Bloom、SSAO 和 MSAA；可采样深度及多采样解析。','辉光、接触遮蔽、抗锯齿可独立开关，拾取仍准确。')]
for title,work,accept in steps:
 D.add_heading(title,2); p('实现内容：'+work); p('验收结果：'+accept)
p('建议每个阶段保留一份可重复打开的验证场景。先实现小范围正确行为，再增加配置和编辑器 UI；CSM 可先做较少级联，六级不是入门门槛。')
page('6 分阶段路线图 下')
steps=[
('7 物理与角色','扩展碰撞形状、力/冲量、查询、事件与脚本注册；CharacterVirtual 和物理插值。','角色能行走、跳跃、上坡、推动物体，子弹可命中施力。'),
('8 骨骼动画','保留层级导入、骨架、片段、GPU 蒙皮，再做过渡和分层混合。','角色播放待机/行走/跑步，切换平滑，阴影跟随动画。'),
('9 天空和雾','解析天空、昼夜、太阳光与环境照明协调、指数高度雾。','天空与太阳光一致变化，远处物体自然融入雾中。'),
('10 集群光照','升级所需 OpenGL 能力；Compute、SSBO、光源集群与调试视图。','大量灯光下测量收益，并与普通前向渲染对照。'),
('11 高级效果','依次增加局部反射探针、贴花、基础透明、WBOIT、透明阴影与 froxel 体积光。','局部反射、弹孔、透明叠加和空气光束均可分别验证。'),
('12 节点与工具','材质 DAG、类型检查、拓扑排序、代码生成、热更新、动态材质与各类预览。','节点材质可保存恢复，编译错误可读，资产编辑能驱动运行结果。'),
('13 工程完善','按需求接 QuickJS、玩法启动配置、反射、性能界面、异步导入和后续线程划分。','脚本能完成玩法；耗时可定位；资源及线程生命周期可控。')]
for title,work,accept in steps:
 D.add_heading(title,2); p('实现内容：'+work); p('验收结果：'+accept)
page('7 首个实施任务与参考资料')
D.add_heading('首个任务 提取 SceneRenderer',2)
p('从 Sandbox/src/SandboxApp.cpp 的 OnUpdate 绘制部分提取绑定 Shader、设置相机和灯光、遍历实体并绘制的逻辑，放入新的 SceneRenderer.h 和 SceneRenderer.cpp。')
p('GameLayer 负责交互和协调，把场景、相机与目标帧缓冲交给渲染器；保留拾取编号到实体的对应关系。第一步不改变画面，然后再引入独立 Material。')
p('随后提取 StartPlay、UpdateRuntime、StopPlay 的脚本与物理管理，形成 SceneRuntime。这样阴影、后处理和动画可以各自扩展，不必继续集中到 GameLayer。')
D.add_heading('实施检查清单',2)
for s in ['现有场景可以正常加载和保存，背包纹理与姿态保持正确。','视口拾取、平移坐标轴及鼠标控制保持正常。','Play 使用运行时副本，Stop 恢复编辑场景。','物理物体下落和接触地面正常，相关测试继续通过。','每项新渲染效果提供开关或调试视图，记录相同场景下的耗时。','材质、灯光、环境、动画和物理配置随对应阶段加入序列化。']:
 p('□ '+s)
D.add_heading('来源与阅读资料',2)
for title,url in [
('视频及作者更新记录','https://www.bilibili.com/video/BV1qrtY6hEmz/'),
('Dawn 官方说明','https://github.com/google/dawn'),
('OpenGL 4.3 官方功能说明','https://www.khronos.org/news/press/khronos-releases-opengl-4.3-specification-with-major-enhancements'),
('Filament 材质与渲染技术文档','https://google.github.io/filament/main/filament.html'),
('Jolt 5.0 架构与确定性说明','https://jrouwe.github.io/JoltPhysicsDocs/5.0.0/index.html'),
('Jolt CharacterVirtual 接口','https://jrouwe.github.io/JoltPhysicsDocs/5.0.0/class_character_virtual.html')]:
 p(title+'\n'+url)
D.save('docs/MyEngine_功能清单与改造路线.docx')
print('saved')
